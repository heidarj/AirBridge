/**
 * @file tests/unit/test_http_auth.cpp
 * @brief Tests nvhttp client auth-state helpers.
 */

#include "../tests_common.h"

#include <chrono>

#include <src/nvhttp.h>

namespace {
  using namespace std::chrono_literals;

  const std::string TEST_CERT = R"(-----BEGIN CERTIFICATE-----
MIIC6zCCAdOgAwIBAgIBATANBgkqhkiG9w0BAQsFADA5MQswCQYDVQQGEwJJVDEW
MBQGA1UECgwNR2FtZXNPbldoYWxlczESMBAGA1UEAwwJbG9jYWxob3N0MB4XDTIy
MDQwOTA5MTYwNVoXDTQyMDQwNDA5MTYwNVowOTELMAkGA1UEBhMCSVQxFjAUBgNV
BAoMDUdhbWVzT25XaGFsZXMxEjAQBgNVBAMMCWxvY2FsaG9zdDCCASIwDQYJKoZI
hvcNAQEBBQADggEPADCCAQoCggEBAMt482VY3ToUuUy6NbMhfxQgI7tJZ8fkNeVp
9WOnHCL9YKR07oXGLGpE0a7vXAy8lcVsOU1Hx+pfbGj56rXsne4Uqf6p2OY/cvfx
uSrGGgn+cKteR4bIJND4Nq6DrdlhIl5bYyZ/4sBHn+L99Zh9elKVtx/lclA8Ra8Q
2kupa7405TnR0lcgRVilRdHHb7HhlvCQfu1Umb3gv4I5TKIkpA/JaBTZoWzIkbAc
V9499JSl9gepsdlX8guljn1UlqKsHAT31vH+YG8wjtqEGYlNIO4N98lw8OEUXmRl
rRSRA+s++FdxBpJG2Lu/RWicRCPylNKcZiv2S1YqT3bDEPKf1LcCAwEAATANBgkq
hkiG9w0BAQsFAAOCAQEAqPBqzvDjl89pZMll3Ge8RS7HeDuzgocrhOcT2jnk4ag7
/TROZuISjDp6+SnL3gPEt7E2OcFAczTg3l/wbT5PFb6vM96saLm4EP0zmLfK1FnM
JDRahKutP9rx6RO5OHqsUB+b4jA4W0L9UnXUoLKbjig501AUix0p52FBxu+HJ90r
HlLs3Vo6nj4Z/PZXrzaz8dtQ/KJMpd/g/9xlo6BKAnRk5SI8KLhO4hW6zG0QA56j
X4wnh1bwdiidqpcgyuKossLOPxbS786WmsesaAWPnpoY6M8aija+ALwNNuWWmyMg
9SVDV76xJzM36Uq7Kg3QJYTlY04WmPIdJHkCtXWf9g==
-----END CERTIFICATE-----)";

  crypto::named_cert_t make_named_cert(crypto::client_trust_status_t trust_status) {
    crypto::named_cert_t named_cert;
    named_cert.name = "test-device";
    named_cert.uuid = "test-device-uuid";
    named_cert.trust_status = trust_status;
    named_cert.cert = TEST_CERT;
    named_cert.cert_fingerprint = crypto::cert_fingerprint(TEST_CERT);
    return named_cert;
  }

  class HttpAuthTest: public testing::Test {
  protected:
    void SetUp() override {
      nvhttp::clear_apple_verification_hook();
      nvhttp::clear_bootstrap_sessions();
      nvhttp::erase_all_clients();
    }

    void TearDown() override {
      nvhttp::clear_apple_verification_hook();
      nvhttp::clear_bootstrap_sessions();
      nvhttp::erase_all_clients();
    }
  };
}  // namespace

TEST_F(HttpAuthTest, PendingBootstrapCertificateIsMatchedByCertChain) {
  crypto::cert_chain_t cert_chain;
  auto pending_named_cert = std::make_shared<crypto::named_cert_t>(make_named_cert(crypto::client_trust_status_t::pending_bootstrap));
  cert_chain.add(pending_named_cert);

  auto x509 = crypto::x509(TEST_CERT);
  crypto::p_named_cert_t matched_named_cert;
  auto err = cert_chain.verify(x509.get(), matched_named_cert);

  EXPECT_EQ(err, nullptr);
  ASSERT_TRUE(matched_named_cert);
  EXPECT_EQ(matched_named_cert->trust_status, crypto::client_trust_status_t::pending_bootstrap);
}

TEST_F(HttpAuthTest, DeniedCertificateIsRejectedByCertChain) {
  crypto::cert_chain_t cert_chain;
  auto denied_named_cert = std::make_shared<crypto::named_cert_t>(make_named_cert(crypto::client_trust_status_t::denied));
  cert_chain.add(denied_named_cert);

  auto x509 = crypto::x509(TEST_CERT);
  crypto::p_named_cert_t matched_named_cert;
  auto err = cert_chain.verify(x509.get(), matched_named_cert);

  EXPECT_NE(err, nullptr);
  EXPECT_FALSE(matched_named_cert);
}

TEST_F(HttpAuthTest, NullClientIsMissingAndRejected) {
  EXPECT_EQ(nvhttp::get_client_auth_state(nullptr), nvhttp::client_auth_state_t::missing);
  EXPECT_FALSE(nvhttp::is_trusted_client(nullptr));
  EXPECT_FALSE(nvhttp::is_bootstrap_eligible_client(nullptr));
}

TEST_F(HttpAuthTest, TrustedClientHasTrustedAccess) {
  auto named_cert = make_named_cert(crypto::client_trust_status_t::trusted);

  EXPECT_EQ(nvhttp::get_client_auth_state(&named_cert), nvhttp::client_auth_state_t::trusted);
  EXPECT_TRUE(nvhttp::is_trusted_client(&named_cert));
  EXPECT_TRUE(nvhttp::is_bootstrap_eligible_client(&named_cert));
}

TEST_F(HttpAuthTest, PendingBootstrapClientIsNotTrustedButIsBootstrapEligible) {
  auto named_cert = make_named_cert(crypto::client_trust_status_t::pending_bootstrap);

  EXPECT_EQ(nvhttp::get_client_auth_state(&named_cert), nvhttp::client_auth_state_t::pending_bootstrap);
  EXPECT_FALSE(nvhttp::is_trusted_client(&named_cert));
  EXPECT_TRUE(nvhttp::is_bootstrap_eligible_client(&named_cert));
}

TEST_F(HttpAuthTest, DeniedClientIsRejectedEverywhere) {
  auto named_cert = make_named_cert(crypto::client_trust_status_t::denied);

  EXPECT_EQ(nvhttp::get_client_auth_state(&named_cert), nvhttp::client_auth_state_t::denied);
  EXPECT_FALSE(nvhttp::is_trusted_client(&named_cert));
  EXPECT_FALSE(nvhttp::is_bootstrap_eligible_client(&named_cert));
}

TEST_F(HttpAuthTest, BootstrapSessionCanBeCreatedAndValidated) {
  auto named_cert = make_named_cert(crypto::client_trust_status_t::pending_bootstrap);

  auto session = nvhttp::create_bootstrap_session(&named_cert, 5s);
  ASSERT_TRUE(session.has_value());
  EXPECT_EQ(session->cert_fingerprint, named_cert.cert_fingerprint);

  auto validation_result = nvhttp::validate_bootstrap_session(session->challenge_id, named_cert.cert_fingerprint);
  EXPECT_EQ(validation_result, nvhttp::bootstrap_session_validation_t::ok);
}

TEST_F(HttpAuthTest, BootstrapSessionValidationFailsForMissingSession) {
  auto validation_result = nvhttp::validate_bootstrap_session("missing-session", "sha256:missing");
  EXPECT_EQ(validation_result, nvhttp::bootstrap_session_validation_t::missing);
}

TEST_F(HttpAuthTest, BootstrapSessionValidationFailsForFingerprintMismatch) {
  auto named_cert = make_named_cert(crypto::client_trust_status_t::pending_bootstrap);

  auto session = nvhttp::create_bootstrap_session(&named_cert, 5s);
  ASSERT_TRUE(session.has_value());

  auto validation_result = nvhttp::validate_bootstrap_session(session->challenge_id, "sha256:other");
  EXPECT_EQ(validation_result, nvhttp::bootstrap_session_validation_t::fingerprint_mismatch);
}

TEST_F(HttpAuthTest, BootstrapSessionValidationFailsForExpiredSession) {
  auto named_cert = make_named_cert(crypto::client_trust_status_t::pending_bootstrap);

  auto session = nvhttp::create_bootstrap_session(&named_cert, 0ms);
  ASSERT_TRUE(session.has_value());

  auto validation_result = nvhttp::validate_bootstrap_session(session->challenge_id, named_cert.cert_fingerprint);
  EXPECT_EQ(validation_result, nvhttp::bootstrap_session_validation_t::expired);
}

TEST_F(HttpAuthTest, VerifiedActivationPromotesPendingClientToTrusted) {
  auto pending_named_cert = std::make_shared<crypto::named_cert_t>(make_named_cert(crypto::client_trust_status_t::pending_bootstrap));
  pending_named_cert->enrollment_method = "cloudkit_pending";
  nvhttp::upsert_client(pending_named_cert);

  auto session = nvhttp::create_bootstrap_session(pending_named_cert.get(), 5s);
  ASSERT_TRUE(session.has_value());

  nvhttp::set_apple_verification_hook([](const nvhttp::apple_verification_request_t &request) {
    EXPECT_EQ(request.app_attest_key_id, "key-123");
    EXPECT_EQ(request.account_subject, "acct-123");
    EXPECT_FALSE(request.challenge.empty());

    return nvhttp::apple_verification_result_t {
      .status = nvhttp::apple_verification_status_t::verified,
      .message = "verified",
      .account_subject = request.account_subject,
      .app_attest_key_id = request.app_attest_key_id,
    };
  });

  nlohmann::json body {
    {"challenge_id", session->challenge_id},
    {"assertion", "signed-assertion"},
    {"app_attest_key_id", "key-123"},
    {"account_subject", "acct-123"}
  };

  auto activation_result = nvhttp::activate_pending_client(pending_named_cert.get(), body);
  EXPECT_EQ(activation_result.status_code, SimpleWeb::StatusCode::success_ok);
  EXPECT_TRUE(activation_result.promoted);
  EXPECT_EQ(activation_result.body.at("verification_state").get<std::string>(), "verified");
  EXPECT_EQ(activation_result.body.at("device_trust_state").get<std::string>(), "trusted");
  EXPECT_FALSE(nvhttp::remove_bootstrap_session(session->challenge_id));

  auto clients = nvhttp::get_all_clients();
  ASSERT_EQ(clients.size(), 1);
  EXPECT_EQ(clients[0].at("trust_status").get<std::string>(), "trusted");
  EXPECT_EQ(clients[0].at("enrollment_method").get<std::string>(), "apple_app_attest");
  EXPECT_EQ(clients[0].at("account_subject").get<std::string>(), "acct-123");
  EXPECT_EQ(clients[0].at("app_attest_key_id").get<std::string>(), "key-123");
}

TEST_F(HttpAuthTest, ActivationRejectsMissingAssertionBeforeCallingVerifier) {
  auto pending_named_cert = std::make_shared<crypto::named_cert_t>(make_named_cert(crypto::client_trust_status_t::pending_bootstrap));
  nvhttp::upsert_client(pending_named_cert);

  auto session = nvhttp::create_bootstrap_session(pending_named_cert.get(), 5s);
  ASSERT_TRUE(session.has_value());

  bool verifier_called = false;
  nvhttp::set_apple_verification_hook([&verifier_called](const nvhttp::apple_verification_request_t &) {
    verifier_called = true;
    return nvhttp::apple_verification_result_t {
      .status = nvhttp::apple_verification_status_t::verified,
      .message = "verified",
    };
  });

  nlohmann::json body {
    {"challenge_id", session->challenge_id},
    {"app_attest_key_id", "key-123"}
  };

  auto activation_result = nvhttp::activate_pending_client(pending_named_cert.get(), body);
  EXPECT_EQ(activation_result.status_code, SimpleWeb::StatusCode::client_error_bad_request);
  EXPECT_FALSE(activation_result.promoted);
  EXPECT_EQ(activation_result.body.at("verification_state").get<std::string>(), "invalid_request");
  EXPECT_EQ(activation_result.body.at("device_trust_state").get<std::string>(), "pending_bootstrap");
  EXPECT_FALSE(verifier_called);

  auto clients = nvhttp::get_all_clients();
  ASSERT_EQ(clients.size(), 1);
  EXPECT_EQ(clients[0].at("trust_status").get<std::string>(), "pending_bootstrap");
}

TEST_F(HttpAuthTest, VerificationFailureLeavesDevicePendingForRetry) {
  auto pending_named_cert = std::make_shared<crypto::named_cert_t>(make_named_cert(crypto::client_trust_status_t::pending_bootstrap));
  nvhttp::upsert_client(pending_named_cert);

  auto session = nvhttp::create_bootstrap_session(pending_named_cert.get(), 5s);
  ASSERT_TRUE(session.has_value());

  nvhttp::set_apple_verification_hook([](const nvhttp::apple_verification_request_t &) {
    return nvhttp::apple_verification_result_t {
      .status = nvhttp::apple_verification_status_t::verification_failed,
      .message = "signature mismatch",
    };
  });

  nlohmann::json body {
    {"challenge_id", session->challenge_id},
    {"assertion", "bad-assertion"},
    {"app_attest_key_id", "key-123"}
  };

  auto activation_result = nvhttp::activate_pending_client(pending_named_cert.get(), body);
  EXPECT_EQ(activation_result.status_code, SimpleWeb::StatusCode::client_error_forbidden);
  EXPECT_FALSE(activation_result.promoted);
  EXPECT_EQ(activation_result.body.at("verification_state").get<std::string>(), "verification_failed");
  EXPECT_EQ(activation_result.body.at("device_trust_state").get<std::string>(), "pending_bootstrap");
  EXPECT_TRUE(activation_result.body.at("can_retry").get<bool>());
  EXPECT_TRUE(nvhttp::remove_bootstrap_session(session->challenge_id));

  auto clients = nvhttp::get_all_clients();
  ASSERT_EQ(clients.size(), 1);
  EXPECT_EQ(clients[0].at("trust_status").get<std::string>(), "pending_bootstrap");
}