/**
 * @file src/apple_bootstrap.h
 * @brief Declarations for CloudKit-backed Apple bootstrap support.
 */
#pragma once

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "crypto.h"
#include "nvhttp.h"

namespace apple_bootstrap {

  struct cloudkit_session_t {
    std::string state;
    std::string access_token;
    std::string refresh_token;
    std::string id_token;
    std::string web_auth_token;
    std::string auth_header_value;
    std::string cookie_header;
    std::string owner_record_name;
    std::string owner_subject;
    std::string authorization_code;
    std::string expires_at;
    bool authenticated {false};
  };

  struct pending_device_t {
    crypto::p_named_cert_t named_cert;
    std::string cloudkit_record_name;
  };

  struct sync_result_t {
    bool success {false};
    bool authenticated {false};
    std::size_t discovered {0};
    std::size_t updated {0};
    std::size_t skipped {0};
    std::string message;
    std::vector<pending_device_t> pending_devices;
  };

  void initialize();
  void shutdown();

  nvhttp::apple_verification_result_t verify_request(const nvhttp::apple_verification_request_t &request);
  sync_result_t sync_pending_devices();
  void schedule_sync();

  nlohmann::json get_auth_status();
  nlohmann::json start_auth_flow(bool open_browser);
  nlohmann::json handle_auth_callback(const std::unordered_map<std::string, std::string> &query_params);

  std::optional<cloudkit_session_t> get_session();

}  // namespace apple_bootstrap