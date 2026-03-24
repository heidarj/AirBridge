/**
 * @file src/apple_bootstrap.cpp
 * @brief Definitions for CloudKit-backed Apple bootstrap support.
 */

#include "apple_bootstrap.h"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

#include <curl/curl.h>

#include "apple_attest.h"
#include "confighttp.h"
#include "entry_handler.h"
#include "file_handler.h"
#include "httpcommon.h"
#include "logging.h"
#include "platform/common.h"

namespace apple_bootstrap {
  namespace {
    using namespace std::literals;
    namespace fs = std::filesystem;

    std::mutex state_mutex;
    cloudkit_session_t session_state;
    std::unordered_map<std::string, pending_device_t> pending_devices_by_fingerprint;
    std::thread sync_thread;
    std::atomic_bool running {false};

    struct http_response_t {
      long status_code {0};
      std::string body;
      std::string error;
    };

    size_t write_to_string(void *contents, size_t size, size_t nmemb, void *userp) {
      auto total = size * nmemb;
      auto *output = static_cast<std::string *>(userp);
      output->append(static_cast<const char *>(contents), total);
      return total;
    }

    fs::path session_file_path() {
      fs::path path = config::apple.cloudkit_session_file;
      if (path.is_relative()) {
        path = platf::appdata() / path;
      }
      return path;
    }

    void save_session_locked() {
      auto path = session_file_path();
      std::error_code error;
      fs::create_directories(path.parent_path(), error);
      nlohmann::json json {
        {"state", session_state.state},
        {"access_token", session_state.access_token},
        {"refresh_token", session_state.refresh_token},
        {"id_token", session_state.id_token},
        {"web_auth_token", session_state.web_auth_token},
        {"auth_header_value", session_state.auth_header_value},
        {"cookie_header", session_state.cookie_header},
        {"owner_record_name", session_state.owner_record_name},
        {"owner_subject", session_state.owner_subject},
        {"authorization_code", session_state.authorization_code},
        {"expires_at", session_state.expires_at},
        {"authenticated", session_state.authenticated}
      };

      std::ofstream out(path);
      out << json.dump(2);
    }

    void load_session_locked() {
      auto path = session_file_path();
      if (!fs::exists(path)) {
        session_state.access_token = config::apple.cloudkit_access_token;
        session_state.refresh_token = config::apple.cloudkit_refresh_token;
        session_state.id_token = config::apple.cloudkit_id_token;
        session_state.web_auth_token = config::apple.cloudkit_web_auth_token;
        session_state.auth_header_value = config::apple.cloudkit_auth_header_value;
        session_state.cookie_header = config::apple.cloudkit_cookie_header;
        session_state.owner_record_name = config::apple.cloudkit_owner_record_name;
        session_state.owner_subject = config::apple.cloudkit_owner_subject;
        session_state.authenticated = !session_state.access_token.empty() || !session_state.auth_header_value.empty() || !session_state.cookie_header.empty() || !session_state.web_auth_token.empty();
        return;
      }

      try {
        std::ifstream in(path);
        nlohmann::json json;
        in >> json;
        session_state.state = json.value("state", "");
        session_state.access_token = json.value("access_token", "");
        session_state.refresh_token = json.value("refresh_token", "");
        session_state.id_token = json.value("id_token", "");
        session_state.web_auth_token = json.value("web_auth_token", "");
        session_state.auth_header_value = json.value("auth_header_value", "");
        session_state.cookie_header = json.value("cookie_header", "");
        session_state.owner_record_name = json.value("owner_record_name", "");
        session_state.owner_subject = json.value("owner_subject", "");
        session_state.authorization_code = json.value("authorization_code", "");
        session_state.expires_at = json.value("expires_at", "");
        session_state.authenticated = json.value("authenticated", false);
      } catch (const std::exception &error) {
        BOOST_LOG(warning) << "Unable to load Apple CloudKit session file: "sv << error.what();
      }
    }

    std::string base_cloudkit_url() {
      return "https://api.apple-cloudkit.com/database/1/" + http::url_escape(config::apple.cloudkit_container_id) + "/" + http::url_escape(config::apple.cloudkit_environment);
    }

    std::string make_callback_url() {
      auto path = config::apple.cloudkit_redirect_path.empty() ? "/api/apple/cloudkit/callback"s : config::apple.cloudkit_redirect_path;
      if (path.front() != '/') {
        path.insert(path.begin(), '/');
      }
      return std::format("https://localhost:{}{}", static_cast<int>(net::map_port(confighttp::PORT_HTTPS)), path);
    }

    http_response_t perform_request(
      const std::string &method,
      const std::string &url,
      const std::optional<std::string> &body,
      const std::vector<std::string> &headers,
      const std::string &cookie_header = {}
    ) {
      http_response_t response;
      CURL *curl = curl_easy_init();
      if (!curl) {
        response.error = "Unable to initialize CURL";
        return response;
      }

      auto cleanup = util::fail_guard([&]() {
        curl_easy_cleanup(curl);
      });

      struct curl_slist *header_list = nullptr;
      auto free_headers = util::fail_guard([&]() {
        if (header_list) {
          curl_slist_free_all(header_list);
        }
      });

      for (const auto &header : headers) {
        header_list = curl_slist_append(header_list, header.c_str());
      }

      curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
      curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
      curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
      curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_to_string);
      curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response.body);
      curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
#ifdef _WIN32
      curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
#endif

      if (header_list) {
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list);
      }
      if (!cookie_header.empty()) {
        curl_easy_setopt(curl, CURLOPT_COOKIE, cookie_header.c_str());
      }

      if (method == "POST") {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
      } else if (method != "GET") {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method.c_str());
      }

      if (body) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body->c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body->size()));
      }

      auto code = curl_easy_perform(curl);
      if (code != CURLE_OK) {
        response.error = curl_easy_strerror(code);
        return response;
      }

      curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response.status_code);
      return response;
    }

    std::vector<std::string> cloudkit_auth_headers_locked(bool json_body = true) {
      std::vector<std::string> headers;
      if (json_body) {
        headers.emplace_back("Content-Type: application/json");
      }
      headers.emplace_back("Accept: application/json");

      if (!config::apple.cloudkit_auth_header_name.empty()) {
        auto value = session_state.auth_header_value.empty() ? config::apple.cloudkit_auth_header_value : session_state.auth_header_value;
        if (!value.empty()) {
          headers.emplace_back(config::apple.cloudkit_auth_header_name + ": " + value);
        }
      } else if (!session_state.access_token.empty()) {
        headers.emplace_back("Authorization: Bearer " + session_state.access_token);
      }

      if (!session_state.web_auth_token.empty()) {
        headers.emplace_back("X-Apple-CloudKit-Web-Auth-Token: " + session_state.web_auth_token);
      }

      return headers;
    }

    std::optional<nlohmann::json> parse_json_response(const http_response_t &response) {
      try {
        return nlohmann::json::parse(response.body.empty() ? "{}" : response.body);
      } catch (...) {
        return std::nullopt;
      }
    }

    std::string ck_string_field(const nlohmann::json &record, const std::string &field_name) {
      if (!record.contains("fields") || !record["fields"].contains(field_name)) {
        return {};
      }

      const auto &field = record["fields"][field_name];
      if (!field.contains("value")) {
        return {};
      }

      if (field["value"].is_string()) {
        return field["value"].get<std::string>();
      }

      if (field["value"].is_number_unsigned()) {
        return std::to_string(field["value"].get<std::uint64_t>());
      }

      if (field["value"].is_number_integer()) {
        return std::to_string(field["value"].get<std::int64_t>());
      }

      return field["value"].dump();
    }

    std::string current_timestamp() {
      auto now = std::chrono::system_clock::now();
      auto now_time = std::chrono::system_clock::to_time_t(now);
      std::tm utc {};
#ifdef _WIN32
      gmtime_s(&utc, &now_time);
#else
      gmtime_r(&now_time, &utc);
#endif
      char buffer[32] {};
      std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
      return buffer;
    }

    pending_device_t pending_device_from_record(const nlohmann::json &record) {
      auto named_cert = std::make_shared<crypto::named_cert_t>();
      named_cert->name = ck_string_field(record, config::apple.cloudkit_device_name_field);
      named_cert->cert = ck_string_field(record, config::apple.cloudkit_certificate_field);
      named_cert->device_id = ck_string_field(record, config::apple.cloudkit_device_id_field);
      named_cert->account_subject = ck_string_field(record, config::apple.cloudkit_account_subject_field);
      named_cert->app_attest_key_id = ck_string_field(record, config::apple.cloudkit_app_attest_key_id_field);
      named_cert->platform = ck_string_field(record, config::apple.cloudkit_platform_field);
      named_cert->app_version = ck_string_field(record, config::apple.cloudkit_app_version_field);
      named_cert->cloudkit_record_name = record.value("recordName", "");
      named_cert->cloudkit_zone = config::apple.cloudkit_zone;
      named_cert->cloudkit_owner_record_name = session_state.owner_record_name;
      named_cert->cloudkit_last_sync = current_timestamp();
      named_cert->trust_status = crypto::client_trust_status_t::pending_bootstrap;
      named_cert->enrollment_method = "cloudkit_pending";
      named_cert->app_attest_environment = config::apple.app_attest_environment;

      auto explicit_fingerprint = ck_string_field(record, config::apple.cloudkit_certificate_fingerprint_field);
      named_cert->cert_fingerprint = explicit_fingerprint.empty() ? crypto::cert_fingerprint(named_cert->cert) : explicit_fingerprint;
      if (named_cert->uuid.empty()) {
        named_cert->uuid = uuid_util::uuid_t::generate().string();
      }
      if (named_cert->name.empty()) {
        named_cert->name = named_cert->device_id.empty() ? named_cert->cert_fingerprint : named_cert->device_id;
      }

      return {
        .named_cert = named_cert,
        .cloudkit_record_name = named_cert->cloudkit_record_name,
      };
    }

    std::optional<nlohmann::json> fetch_current_user_locked() {
      if (config::apple.cloudkit_container_id.empty()) {
        return std::nullopt;
      }

      auto response = perform_request(
        "GET",
        base_cloudkit_url() + "/public/users/caller",
        std::nullopt,
        cloudkit_auth_headers_locked(false),
        session_state.cookie_header
      );
      if (!response.error.empty() || response.status_code < 200 || response.status_code >= 300) {
        return std::nullopt;
      }

      return parse_json_response(response);
    }

    bool refresh_owner_identity_locked() {
      auto response = fetch_current_user_locked();
      if (!response || !response->contains("users") || !(*response)["users"].is_array() || (*response)["users"].empty()) {
        return !session_state.owner_record_name.empty();
      }

      const auto &identity = (*response)["users"][0];
      session_state.owner_record_name = identity.value("userRecordName", session_state.owner_record_name);
      if (identity.contains("lookupInfo") && identity["lookupInfo"].is_object()) {
        session_state.owner_subject = identity["lookupInfo"].value("userRecordName", session_state.owner_subject);
      }
      save_session_locked();
      return !session_state.owner_record_name.empty();
    }

    sync_result_t sync_pending_devices_locked() {
      sync_result_t result;
      result.authenticated = session_state.authenticated;

      if (!config::apple.bootstrap_enabled) {
        result.message = "Apple bootstrap is disabled";
        return result;
      }

      if (config::apple.cloudkit_container_id.empty()) {
        result.message = "CloudKit container is not configured";
        return result;
      }

      if (!session_state.authenticated && config::apple.cloudkit_auth_header_value.empty() && config::apple.cloudkit_access_token.empty()) {
        result.message = "CloudKit session is not authenticated";
        return result;
      }

      if (session_state.owner_record_name.empty()) {
        refresh_owner_identity_locked();
      }

      nlohmann::json body {
        {"query", {
          {"recordType", config::apple.cloudkit_record_type}
        }},
        {"resultsLimit", 200}
      };
      if (!config::apple.cloudkit_zone.empty()) {
        body["zoneID"] = {
          {"zoneName", config::apple.cloudkit_zone}
        };
      }

      auto response = perform_request(
        "POST",
        base_cloudkit_url() + "/private/records/query",
        body.dump(),
        cloudkit_auth_headers_locked(),
        session_state.cookie_header
      );
      if (!response.error.empty()) {
        result.message = "CloudKit request failed: " + response.error;
        return result;
      }
      if (response.status_code < 200 || response.status_code >= 300) {
        result.message = "CloudKit request returned HTTP " + std::to_string(response.status_code);
        return result;
      }

      auto json = parse_json_response(response);
      if (!json || !json->contains("records") || !(*json)["records"].is_array()) {
        result.message = "CloudKit response did not contain records";
        return result;
      }

      std::unordered_map<std::string, pending_device_t> next_pending_devices;
      for (const auto &record : (*json)["records"]) {
        auto pending_device = pending_device_from_record(record);
        if (!pending_device.named_cert || pending_device.named_cert->cert.empty()) {
          ++result.skipped;
          continue;
        }

        auto fingerprint = pending_device.named_cert->cert_fingerprint;
        auto existing = pending_devices_by_fingerprint.find(fingerprint);
        if (existing == std::end(pending_devices_by_fingerprint)) {
          ++result.discovered;
        } else {
          ++result.updated;
        }
        next_pending_devices[fingerprint] = pending_device;
        result.pending_devices.push_back(pending_device);
      }

      pending_devices_by_fingerprint = std::move(next_pending_devices);
      result.success = true;
      result.authenticated = true;
      result.message = "CloudKit sync completed";
      return result;
    }

    std::optional<pending_device_t> lookup_pending_device_locked(const std::string &cert_fingerprint) {
      auto existing = pending_devices_by_fingerprint.find(cert_fingerprint);
      if (existing != std::end(pending_devices_by_fingerprint)) {
        return existing->second;
      }

      auto sync_result = sync_pending_devices_locked();
      if (!sync_result.success) {
        return std::nullopt;
      }

      existing = pending_devices_by_fingerprint.find(cert_fingerprint);
      if (existing == std::end(pending_devices_by_fingerprint)) {
        return std::nullopt;
      }

      return existing->second;
    }
  }

  void initialize() {
    std::lock_guard lock(state_mutex);
    load_session_locked();
    running = true;
    if (config::apple.cloudkit_periodic_sync && config::apple.cloudkit_sync_interval.count() > 0) {
      sync_thread = std::thread([]() {
        while (running) {
          std::this_thread::sleep_for(config::apple.cloudkit_sync_interval);
          if (!running) {
            break;
          }
          auto result = sync_pending_devices();
          if (!result.success && !result.message.empty()) {
            BOOST_LOG(warning) << "Apple CloudKit periodic sync failed: "sv << result.message;
          }
        }
      });
    }
  }

  void shutdown() {
    running = false;
    if (sync_thread.joinable()) {
      sync_thread.join();
    }
  }

  sync_result_t sync_pending_devices() {
    std::lock_guard lock(state_mutex);
    return sync_pending_devices_locked();
  }

  void schedule_sync() {
    auto result = sync_pending_devices();
    if (!result.success && !result.message.empty()) {
      BOOST_LOG(warning) << "Apple CloudKit sync failed: "sv << result.message;
    }
  }

  nvhttp::apple_verification_result_t verify_request(const nvhttp::apple_verification_request_t &request) {
    std::lock_guard lock(state_mutex);
    if (!config::apple.bootstrap_enabled) {
      return {
        .status = nvhttp::apple_verification_status_t::unsupported,
        .message = "Apple bootstrap is disabled",
      };
    }

    auto pending_device = lookup_pending_device_locked(request.cert_fingerprint);
    if (!pending_device) {
      return {
        .status = nvhttp::apple_verification_status_t::verification_failed,
        .message = "Pending CloudKit registration was not found for this certificate",
      };
    }

    if (!pending_device->named_cert->app_attest_key_id.empty() && pending_device->named_cert->app_attest_key_id != request.app_attest_key_id) {
      return {
        .status = nvhttp::apple_verification_status_t::verification_failed,
        .message = "App Attest key identifier does not match the pending CloudKit record",
      };
    }

    if (!request.account_subject.empty() && !pending_device->named_cert->account_subject.empty() && request.account_subject != pending_device->named_cert->account_subject) {
      return {
        .status = nvhttp::apple_verification_status_t::verification_failed,
        .message = "Account subject does not match the pending CloudKit record",
      };
    }

    apple_attest::request_t attest_request {
      .challenge_id = request.challenge_id,
      .challenge = request.challenge,
      .cert_fingerprint = request.cert_fingerprint,
      .key_id = request.app_attest_key_id,
      .attestation = request.attestation,
      .assertion = request.assertion,
      .client_data = request.client_data,
      .known_public_key_pem = request.known_app_attest_public_key_pem.empty() ? pending_device->named_cert->app_attest_public_key_pem : request.known_app_attest_public_key_pem,
      .known_counter = request.known_app_attest_counter.value_or(pending_device->named_cert->app_attest_counter),
    };

    auto attest_result = apple_attest::verify(attest_request, config::apple);
    if (!attest_result.verified) {
      return {
        .status = attest_result.transient_error ? nvhttp::apple_verification_status_t::transient_error : nvhttp::apple_verification_status_t::verification_failed,
        .message = attest_result.message,
        .account_subject = pending_device->named_cert->account_subject,
        .app_attest_key_id = request.app_attest_key_id,
      };
    }

    return {
      .status = nvhttp::apple_verification_status_t::verified,
      .message = attest_result.message,
      .account_subject = pending_device->named_cert->account_subject,
      .app_attest_key_id = request.app_attest_key_id,
      .app_attest_public_key_pem = attest_result.public_key_pem,
      .app_attest_receipt = attest_result.receipt,
      .app_attest_environment = attest_result.environment,
      .app_attest_counter = attest_result.counter,
    };
  }

  nlohmann::json get_auth_status() {
    std::lock_guard lock(state_mutex);
    return {
      {"authenticated", session_state.authenticated},
      {"owner_record_name", session_state.owner_record_name},
      {"owner_subject", session_state.owner_subject},
      {"has_access_token", !session_state.access_token.empty()},
      {"has_web_auth_token", !session_state.web_auth_token.empty()},
      {"has_cookie_header", !session_state.cookie_header.empty()},
      {"state", session_state.state}
    };
  }

  nlohmann::json start_auth_flow(bool open_browser) {
    std::lock_guard lock(state_mutex);
    session_state.state = crypto::rand_alphabet(32);
    save_session_locked();

    if (config::apple.cloudkit_auth_url.empty()) {
      return {
        {"status", false},
        {"message", "CloudKit auth URL is not configured"}
      };
    }

    auto url = config::apple.cloudkit_auth_url;
    auto joiner = url.find('?') == std::string::npos ? '?' : '&';
    url += joiner;
    url += "client_id=" + http::url_escape(config::apple.cloudkit_client_id);
    url += "&redirect_uri=" + http::url_escape(make_callback_url());
    if (!config::apple.cloudkit_scope.empty()) {
      url += "&scope=" + http::url_escape(config::apple.cloudkit_scope);
    }
    url += "&response_type=code";
    url += "&state=" + http::url_escape(session_state.state);

    if (open_browser || config::apple.cloudkit_auto_open_browser) {
      platf::open_url(url);
    }

    return {
      {"status", true},
      {"url", url},
      {"callback", make_callback_url()},
      {"state", session_state.state}
    };
  }

  nlohmann::json handle_auth_callback(const std::unordered_map<std::string, std::string> &query_params) {
    std::lock_guard lock(state_mutex);

    auto state_it = query_params.find("state");
    if (!session_state.state.empty() && state_it != std::end(query_params) && state_it->second != session_state.state) {
      return {
        {"status", false},
        {"message", "Apple CloudKit callback state mismatch"}
      };
    }

    if (auto it = query_params.find("code"); it != std::end(query_params)) {
      session_state.authorization_code = it->second;
    }
    if (auto it = query_params.find("access_token"); it != std::end(query_params)) {
      session_state.access_token = it->second;
    }
    if (auto it = query_params.find("refresh_token"); it != std::end(query_params)) {
      session_state.refresh_token = it->second;
    }
    if (auto it = query_params.find("id_token"); it != std::end(query_params)) {
      session_state.id_token = it->second;
    }
    if (auto it = query_params.find("web_auth_token"); it != std::end(query_params)) {
      session_state.web_auth_token = it->second;
    }
    if (auto it = query_params.find("auth_header_value"); it != std::end(query_params)) {
      session_state.auth_header_value = it->second;
    }
    if (auto it = query_params.find("cookie_header"); it != std::end(query_params)) {
      session_state.cookie_header = it->second;
    }

    if (!config::apple.cloudkit_token_url.empty() && !session_state.authorization_code.empty() && !config::apple.cloudkit_client_id.empty()) {
      auto redirect_uri = make_callback_url();
      auto body = "grant_type=authorization_code&code=" + http::url_escape(session_state.authorization_code)
        + "&client_id=" + http::url_escape(config::apple.cloudkit_client_id)
        + "&redirect_uri=" + http::url_escape(redirect_uri);
      if (!config::apple.cloudkit_client_secret.empty()) {
        body += "&client_secret=" + http::url_escape(config::apple.cloudkit_client_secret);
      }

      auto response = perform_request(
        "POST",
        config::apple.cloudkit_token_url,
        body,
        {
          "Content-Type: application/x-www-form-urlencoded",
          "Accept: application/json"
        }
      );
      if (response.error.empty() && response.status_code >= 200 && response.status_code < 300) {
        auto json = parse_json_response(response);
        if (json) {
          session_state.access_token = json->value("access_token", session_state.access_token);
          session_state.refresh_token = json->value("refresh_token", session_state.refresh_token);
          session_state.id_token = json->value("id_token", session_state.id_token);
          session_state.web_auth_token = json->value("web_auth_token", session_state.web_auth_token);
          session_state.auth_header_value = json->value("auth_header_value", session_state.auth_header_value);
          session_state.cookie_header = json->value("cookie_header", session_state.cookie_header);
        }
      }
    }

    session_state.authenticated = !session_state.access_token.empty() || !session_state.auth_header_value.empty() || !session_state.cookie_header.empty() || !session_state.web_auth_token.empty();
    if (session_state.authenticated && session_state.owner_record_name.empty()) {
      refresh_owner_identity_locked();
    }
    save_session_locked();

    return {
      {"status", session_state.authenticated},
      {"authenticated", session_state.authenticated},
      {"owner_record_name", session_state.owner_record_name},
      {"owner_subject", session_state.owner_subject}
    };
  }

  std::optional<cloudkit_session_t> get_session() {
    std::lock_guard lock(state_mutex);
    if (!session_state.authenticated) {
      return std::nullopt;
    }
    return session_state;
  }

}  // namespace apple_bootstrap