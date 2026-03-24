/**
 * @file src/apple_attest.cpp
 * @brief Definitions for Apple App Attest verification.
 */

#include "apple_attest.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>

#include <openssl/asn1.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/obj_mac.h>
#include <openssl/pem.h>
#include <openssl/x509v3.h>
#include <Simple-Web-Server/crypto.hpp>

#include "crypto.h"

namespace apple_attest {
  namespace {
    using namespace std::literals;

    constexpr std::string_view APP_ATTEST_ROOT_PEM = R"PEM(-----BEGIN CERTIFICATE-----
MIICITCCAaegAwIBAgIQC/O+DvHN0uD7jG5yH2IXmDAKBggqhkjOPQQDAzBSMSYw
JAYDVQQDDB1BcHBsZSBBcHAgQXR0ZXN0YXRpb24gUm9vdCBDQTETMBEGA1UECgwK
QXBwbGUgSW5jLjETMBEGA1UECAwKQ2FsaWZvcm5pYTAeFw0yMDAzMTgxODMyNTNa
Fw00NTAzMTUwMDAwMDBaMFIxJjAkBgNVBAMMHUFwcGxlIEFwcCBBdHRlc3RhdGlv
biBSb290IENBMRMwEQYDVQQKDApBcHBsZSBJbmMuMRMwEQYDVQQIDApDYWxpZm9y
bmlhMHYwEAYHKoZIzj0CAQYFK4EEACIDYgAERTHhmLW07ATaFQIEVwTtT4dyctdh
NbJhFs/Ii2FdCgAHGbpphY3+d8qjuDngIN3WVhQUBHAoMeQ/cLiP1sOUtgjqK9au
Yen1mMEvRq9Sk3Jm5X8U62H+xTD3FE9TgS41o0IwQDAPBgNVHRMBAf8EBTADAQH/
MB0GA1UdDgQWBBSskRBTM72+aEH/pwyp5frq5eWKoTAOBgNVHQ8BAf8EBAMCAQYw
CgYIKoZIzj0EAwMDaAAwZQIwQgFGnByvsiVbpTKwSga0kP0e8EeDS4+sQmTvb7vn
53O5+FRXgeLhpJ06ysC5PrOyAjEAp5U4xDgEgllF7En3VcE3iexZZtKeYnpqtijV
oyFraWVIyd/dganmrduC1bmTBGwD
-----END CERTIFICATE-----)PEM";

    struct parsed_authenticator_data_t {
      std::array<std::uint8_t, 32> rp_id_hash {};
      std::uint8_t flags {0};
      std::uint32_t counter {0};
      std::array<std::uint8_t, 16> aaguid {};
      std::vector<std::uint8_t> credential_id;
      std::vector<std::uint8_t> cose_key;
    };

    std::vector<std::uint8_t> decode_base64(const std::string &value) {
      auto decoded = SimpleWeb::Crypto::Base64::decode(value);
      return {decoded.begin(), decoded.end()};
    }

    std::vector<std::uint8_t> json_bytes(const nlohmann::json &node) {
      if (node.is_binary()) {
        auto *binary = node.get_binary();
        return {binary->begin(), binary->end()};
      }

      if (node.is_array()) {
        std::vector<std::uint8_t> bytes;
        bytes.reserve(node.size());
        for (const auto &element : node) {
          bytes.push_back(static_cast<std::uint8_t>(element.get<int>()));
        }
        return bytes;
      }

      if (node.is_string()) {
        return decode_base64(node.get<std::string>());
      }

      return {};
    }

    std::optional<nlohmann::json> parse_cbor(const std::string &base64) {
      try {
        auto bytes = decode_base64(base64);
        return nlohmann::json::from_cbor(bytes, true, true, nlohmann::json::cbor_tag_handler_t::store);
      } catch (...) {
        return std::nullopt;
      }
    }

    std::string load_root_cert(const config::apple_t &config) {
      if (!config.app_attest_root_cert.empty()) {
        std::ifstream in(config.app_attest_root_cert);
        if (in) {
          return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        }
      }

      return std::string(APP_ATTEST_ROOT_PEM);
    }

    std::optional<parsed_authenticator_data_t> parse_authenticator_data(const std::vector<std::uint8_t> &bytes, bool expect_attested_credential_data) {
      if (bytes.size() < 37) {
        return std::nullopt;
      }

      parsed_authenticator_data_t parsed;
      std::copy_n(bytes.begin(), parsed.rp_id_hash.size(), parsed.rp_id_hash.begin());
      parsed.flags = bytes[32];
      parsed.counter = (static_cast<std::uint32_t>(bytes[33]) << 24)
        | (static_cast<std::uint32_t>(bytes[34]) << 16)
        | (static_cast<std::uint32_t>(bytes[35]) << 8)
        | static_cast<std::uint32_t>(bytes[36]);

      if (!expect_attested_credential_data) {
        return parsed;
      }

      if (bytes.size() < 55) {
        return std::nullopt;
      }

      auto offset = std::size_t {37};
      std::copy_n(bytes.begin() + static_cast<long>(offset), parsed.aaguid.size(), parsed.aaguid.begin());
      offset += parsed.aaguid.size();

      auto credential_id_length = (static_cast<std::uint16_t>(bytes[offset]) << 8) | static_cast<std::uint16_t>(bytes[offset + 1]);
      offset += 2;
      if (bytes.size() < offset + credential_id_length) {
        return std::nullopt;
      }

      parsed.credential_id.assign(bytes.begin() + static_cast<long>(offset), bytes.begin() + static_cast<long>(offset + credential_id_length));
      offset += credential_id_length;
      parsed.cose_key.assign(bytes.begin() + static_cast<long>(offset), bytes.end());
      return parsed;
    }

    std::vector<std::uint8_t> sha256_bytes(const std::string_view &input) {
      auto digest = crypto::hash(input);
      return {digest.begin(), digest.end()};
    }

    std::vector<std::uint8_t> sha256_bytes(const std::vector<std::uint8_t> &input) {
      auto digest = crypto::hash({reinterpret_cast<const char *>(input.data()), input.size()});
      return {digest.begin(), digest.end()};
    }

    std::string expected_app_id(const config::apple_t &config) {
      return config.expected_team_id + "." + config.expected_bundle_id;
    }

    bool verify_certificate_chain(X509 *leaf, const std::vector<std::vector<std::uint8_t>> &intermediates, const config::apple_t &config) {
      crypto::x509_t root_cert {crypto::x509(load_root_cert(config))};
      if (!root_cert) {
        return false;
      }

      auto *store = X509_STORE_new();
      auto *ctx = X509_STORE_CTX_new();
      auto *chain = sk_X509_new_null();
      if (!store || !ctx || !chain) {
        if (chain) {
          sk_X509_free(chain);
        }
        if (ctx) {
          X509_STORE_CTX_free(ctx);
        }
        if (store) {
          X509_STORE_free(store);
        }
        return false;
      }

      X509_STORE_add_cert(store, root_cert.get());

      for (const auto &intermediate_der : intermediates) {
        const unsigned char *raw = intermediate_der.data();
        X509 *intermediate = d2i_X509(nullptr, &raw, static_cast<long>(intermediate_der.size()));
        if (!intermediate) {
          sk_X509_pop_free(chain, X509_free);
          X509_STORE_CTX_free(ctx);
          X509_STORE_free(store);
          return false;
        }
        sk_X509_push(chain, intermediate);
      }

      auto ok = X509_STORE_CTX_init(ctx, store, leaf, chain) == 1 && X509_verify_cert(ctx) == 1;

      sk_X509_pop_free(chain, X509_free);
      X509_STORE_CTX_free(ctx);
      X509_STORE_free(store);
      return ok;
    }

    std::optional<std::vector<std::uint8_t>> extract_extension_octet_string(X509 *cert, const char *oid_text) {
      auto *obj = OBJ_txt2obj(oid_text, 1);
      if (!obj) {
        return std::nullopt;
      }

      auto extension_index = X509_get_ext_by_OBJ(cert, obj, -1);
      ASN1_OBJECT_free(obj);
      if (extension_index < 0) {
        return std::nullopt;
      }

      auto *extension = X509_get_ext(cert, extension_index);
      if (!extension) {
        return std::nullopt;
      }

      auto *extension_data = X509_EXTENSION_get_data(extension);
      const unsigned char *raw = ASN1_STRING_get0_data(extension_data);
      auto length = ASN1_STRING_length(extension_data);
      auto *sequence = d2i_ASN1_SEQUENCE_ANY(nullptr, &raw, length);
      if (!sequence || sk_ASN1_TYPE_num(sequence) == 0) {
        if (sequence) {
          sk_ASN1_TYPE_pop_free(sequence, ASN1_TYPE_free);
        }
        return std::nullopt;
      }

      auto *first = sk_ASN1_TYPE_value(sequence, 0);
      std::vector<std::uint8_t> result;
      if (first && first->type == V_ASN1_OCTET_STRING && first->value.octet_string) {
        auto *octets = first->value.octet_string;
        auto *octet_data = ASN1_STRING_get0_data(octets);
        result.assign(octet_data, octet_data + ASN1_STRING_length(octets));
      }
      sk_ASN1_TYPE_pop_free(sequence, ASN1_TYPE_free);
      if (result.empty()) {
        return std::nullopt;
      }
      return result;
    }

    std::optional<std::vector<std::uint8_t>> ec_uncompressed_public_key(const crypto::pkey_t &pkey) {
      auto *ec_key = EVP_PKEY_get0_EC_KEY(pkey.get());
      if (!ec_key) {
        return std::nullopt;
      }

      auto *group = EC_KEY_get0_group(ec_key);
      auto *point = EC_KEY_get0_public_key(ec_key);
      if (!group || !point) {
        return std::nullopt;
      }

      auto length = EC_POINT_point2oct(group, point, POINT_CONVERSION_UNCOMPRESSED, nullptr, 0, nullptr);
      if (length == 0) {
        return std::nullopt;
      }

      std::vector<std::uint8_t> public_key(length);
      if (EC_POINT_point2oct(group, point, POINT_CONVERSION_UNCOMPRESSED, public_key.data(), public_key.size(), nullptr) != length) {
        return std::nullopt;
      }

      return public_key;
    }

    bool verify_raw_ecdsa_signature(const crypto::pkey_t &pkey, const std::vector<std::uint8_t> &digest, const std::vector<std::uint8_t> &signature) {
      auto *ec_key = EVP_PKEY_get0_EC_KEY(pkey.get());
      if (!ec_key) {
        return false;
      }

      return ECDSA_verify(0, digest.data(), static_cast<int>(digest.size()), signature.data(), static_cast<int>(signature.size()), ec_key) == 1;
    }

    std::string pem_public_key(const crypto::pkey_t &pkey) {
      auto bio = crypto::bio_t {BIO_new(BIO_s_mem())};
      if (!bio || PEM_write_bio_PUBKEY(bio.get(), pkey.get()) != 1) {
        return {};
      }

      char *data = nullptr;
      auto length = BIO_get_mem_data(bio.get(), &data);
      if (length <= 0 || !data) {
        return {};
      }

      return {data, static_cast<std::size_t>(length)};
    }

    bool matches_production_aaguid(const std::array<std::uint8_t, 16> &aaguid) {
      static constexpr std::array<std::uint8_t, 16> expected {
        'a', 'p', 'p', 'a', 't', 't', 'e', 's', 't', 0, 0, 0, 0, 0, 0, 0
      };
      return aaguid == expected;
    }

    bool matches_non_production_aaguid(const std::array<std::uint8_t, 16> &aaguid) {
      static constexpr std::array<std::uint8_t, 16> develop {
        'a', 'p', 'p', 'a', 't', 't', 'e', 's', 't', 'd', 'e', 'v', 'e', 'l', 'o', 'p'
      };
      static constexpr std::array<std::uint8_t, 16> sandbox {
        'a', 'p', 'p', 'a', 't', 't', 'e', 's', 't', 's', 'a', 'n', 'd', 'b', 'o', 'x'
      };
      return aaguid == develop || aaguid == sandbox;
    }

    bool validate_aaguid(const std::array<std::uint8_t, 16> &aaguid, const config::apple_t &config) {
      if (config.app_attest_environment == "production") {
        return matches_production_aaguid(aaguid);
      }

      return matches_non_production_aaguid(aaguid);
    }

    std::optional<nlohmann::json> parse_client_data_json(const std::string &client_data) {
      try {
        return nlohmann::json::parse(client_data);
      } catch (...) {
        return std::nullopt;
      }
    }
  }

  result_t verify(const request_t &request, const config::apple_t &config) {
    if (config.expected_team_id.empty() || config.expected_bundle_id.empty()) {
      return {
        .verified = false,
        .message = "Apple bootstrap verifier is missing expected team or bundle identifiers",
      };
    }

    auto expected_app_id_hash = sha256_bytes(expected_app_id(config));

    if (!request.attestation.empty()) {
      auto decoded = parse_cbor(request.attestation);
      if (!decoded) {
        return {
          .verified = false,
          .message = "Malformed App Attest attestation object",
        };
      }

      if (!decoded->contains("fmt") || !decoded->contains("attStmt") || !decoded->contains("authData")) {
        return {
          .verified = false,
          .message = "App Attest attestation object is missing required fields",
        };
      }

      if ((*decoded)["fmt"] != "apple-appattest") {
        return {
          .verified = false,
          .message = "Unexpected App Attest format",
        };
      }

      auto auth_data = json_bytes((*decoded)["authData"]);
      auto parsed_auth_data = parse_authenticator_data(auth_data, true);
      if (!parsed_auth_data) {
        return {
          .verified = false,
          .message = "Malformed App Attest authenticator data",
        };
      }

      if (!std::equal(expected_app_id_hash.begin(), expected_app_id_hash.end(), parsed_auth_data->rp_id_hash.begin(), parsed_auth_data->rp_id_hash.end())) {
        return {
          .verified = false,
          .message = "App Attest RP ID hash mismatch",
        };
      }

      if (parsed_auth_data->counter != 0) {
        return {
          .verified = false,
          .message = "App Attest attestation counter must be zero",
        };
      }

      if (!validate_aaguid(parsed_auth_data->aaguid, config)) {
        return {
          .verified = false,
          .message = "Unexpected App Attest environment marker",
        };
      }

      auto key_id_bytes = decode_base64(request.key_id);
      if (parsed_auth_data->credential_id != key_id_bytes) {
        return {
          .verified = false,
          .message = "App Attest credential ID does not match key identifier",
        };
      }

      auto att_stmt = (*decoded)["attStmt"];
      if (!att_stmt.contains("x5c") || !att_stmt["x5c"].is_array() || att_stmt["x5c"].empty()) {
        return {
          .verified = false,
          .message = "App Attest attestation chain is missing",
        };
      }

      std::vector<std::vector<std::uint8_t>> x5c;
      for (const auto &entry : att_stmt["x5c"]) {
        auto bytes = json_bytes(entry);
        if (bytes.empty()) {
          return {
            .verified = false,
            .message = "App Attest attestation chain contains an invalid certificate",
          };
        }
        x5c.push_back(std::move(bytes));
      }

      const unsigned char *leaf_ptr = x5c.front().data();
      X509 *leaf_cert = d2i_X509(nullptr, &leaf_ptr, static_cast<long>(x5c.front().size()));
      if (!leaf_cert) {
        return {
          .verified = false,
          .message = "Unable to parse App Attest leaf certificate",
        };
      }

      auto leaf_guard = util::fail_guard([&]() {
        X509_free(leaf_cert);
      });

      std::vector<std::vector<std::uint8_t>> intermediate_chain;
      if (x5c.size() > 1) {
        intermediate_chain.assign(x5c.begin() + 1, x5c.end());
      }

      if (!verify_certificate_chain(leaf_cert, intermediate_chain, config)) {
        return {
          .verified = false,
          .message = "App Attest certificate chain verification failed",
        };
      }

      auto client_data_hash = sha256_bytes(request.challenge);
      std::vector<std::uint8_t> nonce_input = auth_data;
      nonce_input.insert(nonce_input.end(), client_data_hash.begin(), client_data_hash.end());
      auto nonce = sha256_bytes(nonce_input);

      auto extension_nonce = extract_extension_octet_string(leaf_cert, "1.2.840.113635.100.8.2");
      if (!extension_nonce || *extension_nonce != nonce) {
        return {
          .verified = false,
          .message = "App Attest nonce validation failed",
        };
      }

      crypto::pkey_t public_key {X509_get_pubkey(leaf_cert)};
      if (!public_key) {
        return {
          .verified = false,
          .message = "Unable to extract App Attest public key",
        };
      }

      auto public_key_bytes = ec_uncompressed_public_key(public_key);
      if (!public_key_bytes) {
        return {
          .verified = false,
          .message = "Unable to extract App Attest uncompressed public key",
        };
      }

      auto public_key_hash = sha256_bytes(*public_key_bytes);
      auto expected_key_id = SimpleWeb::Crypto::Base64::encode(std::string(reinterpret_cast<const char *>(public_key_hash.data()), public_key_hash.size()));
      if (expected_key_id != request.key_id) {
        return {
          .verified = false,
          .message = "App Attest key identifier mismatch",
        };
      }

      std::string receipt;
      if (att_stmt.contains("receipt")) {
        auto receipt_bytes = json_bytes(att_stmt["receipt"]);
        receipt = SimpleWeb::Crypto::Base64::encode(std::string(reinterpret_cast<const char *>(receipt_bytes.data()), receipt_bytes.size()));
      }

      return {
        .verified = true,
        .message = "App Attest attestation verified",
        .public_key_pem = pem_public_key(public_key),
        .receipt = std::move(receipt),
        .environment = config.app_attest_environment,
        .counter = 0u,
      };
    }

    if (request.assertion.empty() || request.client_data.empty() || request.known_public_key_pem.empty()) {
      return {
        .verified = false,
        .message = "App Attest assertion verification is missing required fields",
      };
    }

    auto client_data = parse_client_data_json(request.client_data);
    if (!client_data || !client_data->is_object()) {
      return {
        .verified = false,
        .message = "App Attest assertion client_data must be valid JSON",
      };
    }

    if (client_data->value("challenge", "") != request.challenge) {
      return {
        .verified = false,
        .message = "App Attest assertion challenge mismatch",
      };
    }

    if (client_data->value("cert_fingerprint", "") != request.cert_fingerprint) {
      return {
        .verified = false,
        .message = "App Attest assertion certificate fingerprint mismatch",
      };
    }

    auto decoded = parse_cbor(request.assertion);
    if (!decoded || !decoded->contains("signature") || !decoded->contains("authenticatorData")) {
      return {
        .verified = false,
        .message = "Malformed App Attest assertion object",
      };
    }

    auto authenticator_data = json_bytes((*decoded)["authenticatorData"]);
    auto parsed_auth_data = parse_authenticator_data(authenticator_data, false);
    if (!parsed_auth_data) {
      return {
        .verified = false,
        .message = "Malformed App Attest assertion authenticator data",
      };
    }

    if (!std::equal(expected_app_id_hash.begin(), expected_app_id_hash.end(), parsed_auth_data->rp_id_hash.begin(), parsed_auth_data->rp_id_hash.end())) {
      return {
        .verified = false,
        .message = "App Attest assertion RP ID hash mismatch",
      };
    }

    if (parsed_auth_data->counter <= request.known_counter) {
      return {
        .verified = false,
        .message = "App Attest assertion counter did not advance",
      };
    }

    auto public_key = crypto::pkey(request.known_public_key_pem);
    if (!public_key) {
      return {
        .verified = false,
        .message = "Stored App Attest public key is invalid",
      };
    }

    auto client_data_hash = sha256_bytes(request.client_data);
    std::vector<std::uint8_t> nonce_input = authenticator_data;
    nonce_input.insert(nonce_input.end(), client_data_hash.begin(), client_data_hash.end());
    auto nonce = sha256_bytes(nonce_input);
    auto signature = json_bytes((*decoded)["signature"]);
    if (!verify_raw_ecdsa_signature(public_key, nonce, signature)) {
      return {
        .verified = false,
        .message = "App Attest assertion signature verification failed",
      };
    }

    return {
      .verified = true,
      .message = "App Attest assertion verified",
      .environment = config.app_attest_environment,
      .counter = parsed_auth_data->counter,
    };
  }

}  // namespace apple_attest