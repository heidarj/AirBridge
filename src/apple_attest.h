/**
 * @file src/apple_attest.h
 * @brief Declarations for Apple App Attest verification.
 */
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "config.h"

namespace apple_attest {

  struct request_t {
    std::string challenge_id;
    std::string challenge;
    std::string cert_fingerprint;
    std::string key_id;
    std::string attestation;
    std::string assertion;
    std::string client_data;
    std::string known_public_key_pem;
    uint32_t known_counter {0};
  };

  struct result_t {
    bool verified {false};
    bool transient_error {false};
    std::string message;
    std::string public_key_pem;
    std::string receipt;
    std::string environment;
    std::optional<uint32_t> counter;
  };

  result_t verify(const request_t &request, const config::apple_t &config);

}  // namespace apple_attest