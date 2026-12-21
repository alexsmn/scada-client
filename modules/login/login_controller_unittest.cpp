#include "modules/login/login_controller.h"

#include "aui/dialog_service_mock.h"
#include "aui/translation.h"
#include "base/callback_awaitable.h"
#include "base/file_settings_store.h"
#include "base/memory_secret_store.h"
#include "base/memory_settings_store.h"
#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "common/test/scoped_temp_dir.h"
#include "opcua/client/application_pki.h"
#include "opcua/transport/binary/crypto.h"
#include "scada/co_result.h"
#include "scada/data_services_factory.h"
#include "scada/session_service_mock.h"

#include <gmock/gmock.h>
#include <transport/transport_factory.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace testing;

namespace {

class NullTransportFactory final : public transport::TransportFactory {
 public:
  transport::expected<transport::any_transport> CreateTransport(
      const transport::TransportString&,
      const transport::executor&,
      const transport::log_source&) override {
    return transport::ERR_NOT_IMPLEMENTED;
  }
};

class DeferredStatus {
 public:
  scada::CoStatus Wait(AnyExecutor executor) {
    auto [status] = co_await CallbackToAwaitable<scada::Status>(
        std::move(executor),
        [this](auto callback) { callback_ = std::move(callback); });
    co_return status;
  }

  void Resolve(scada::Status status = scada::StatusCode::Good) {
    callback_(std::move(status));
  }

 private:
  std::function<void(scada::Status)> callback_;
};

template <class T>
class DeferredValue {
 public:
  Awaitable<T> Wait(AnyExecutor executor) {
    auto [error, value] = co_await CallbackToAwaitable<std::exception_ptr, T>(
        std::move(executor),
        [this](auto callback) { callback_ = std::move(callback); });
    if (error) {
      std::rethrow_exception(error);
    }
    co_return std::move(value);
  }

  void Resolve(T value) { callback_(nullptr, std::move(value)); }

 private:
  std::function<void(std::exception_ptr, T)> callback_;
};

#if defined(_MSC_VER)
#define TEST_NOINLINE __declspec(noinline)
#else
#define TEST_NOINLINE __attribute__((noinline))
#endif

// Overwrites the stack region below the current frame so that a dangling
// reference into an already-popped frame reads garbage instead of
// coincidentally intact bytes. Turns stack-lifetime bugs (e.g. a coroutine
// resuming through a dead temporary closure) into deterministic failures.
TEST_NOINLINE void ScribbleStack() {
  std::uint8_t garbage[16384];
  volatile std::uint8_t* p = garbage;
  for (size_t i = 0; i < sizeof(garbage); ++i)
    p[i] = 0xAB;
}

// Runs ready tasks batch by batch, scribbling the stack between batches, so
// no queued continuation can rely on dead stack memory surviving until it
// resumes.
void DrainWithStackScribble(TestExecutor& executor) {
  while (executor.HasReadyTasks()) {
    executor.Poll();
    ScribbleStack();
  }
}

scada::SessionService* scada_session_service = nullptr;

bool CreateScadaStubDataServices(const DataServicesContext&,
                                 DataServices& services) {
  if (scada_session_service) {
    services.session_service_ = std::shared_ptr<scada::SessionService>(
        scada_session_service, [](scada::SessionService*) {});
  }
  return true;
}

bool CreateVidiconStubDataServices(const DataServicesContext&, DataServices&) {
  return true;
}

REGISTER_DATA_SERVICES("Scada",
                       u"Telecontrol",
                       CreateScadaStubDataServices,
                       "");
REGISTER_DATA_SERVICES("Vidicon",
                       u"Vidicon",
                       CreateVidiconStubDataServices,
                       "");

class TestLoginController : public LoginController {
 public:
  using LoginController::LoginController;

  void CompleteLoginForTest(std::string server_type) {
    server_type_ = std::move(server_type);
    OnLoginCompleted();
  }

  using LoginController::MakeSecuritySettings;
};

// Writes a freshly generated certificate for `host` into `dir` and returns its
// SHA-256 fingerprint, the form the trust prompt shows.
std::string PlaceCertificate(const std::filesystem::path& dir,
                             const std::string& name,
                             const std::string& host) {
  const std::vector<std::string> dns_names{host};
  auto generated =
      opcua::binary::crypto::GenerateApplicationInstanceCertificate(
          "urn:telecontrol:scada:server", "server", dns_names, 30);
  EXPECT_TRUE(generated.ok());
  std::filesystem::create_directories(dir);
  std::ofstream{dir / name} << generated->certificate_pem;
  auto certificate =
      opcua::binary::crypto::LoadPemCertificate(generated->certificate_pem);
  return opcua::binary::crypto::CertificateSha256Fingerprint(*certificate);
}

int FindServerTypeIndex(std::string_view name) {
  const auto& services = GetDataServicesInfoList();
  const auto it = std::ranges::find_if(
      services, [name](const auto& info) { return info.name == name; });
  EXPECT_NE(it, services.end());
  return static_cast<int>(std::distance(services.begin(), it));
}

DataServicesContext MakeServicesContext(
    AnyExecutor executor,
    transport::TransportFactory& transport_factory) {
  return {.logger = {},
          .executor = std::move(executor),
          .transport_factory = transport_factory,
          .service_log_params = {}};
}

std::shared_ptr<TestLoginController> CreateController(
    AnyExecutor executor,
    DialogService& dialog_service,
    std::shared_ptr<SettingsStore> settings_store,
    transport::TransportFactory& transport_factory,
    std::shared_ptr<SecretStore> secret_store = {}) {
  auto controller = std::make_shared<TestLoginController>(
      executor, MakeServicesContext(executor, transport_factory),
      dialog_service, std::move(settings_store), std::move(secret_store));
  controller->SetServerTypeIndex(FindServerTypeIndex("Scada"));
  controller->server_host = "scada-host";
  controller->user_name = u"ivan";
  controller->password = u"secret";
  controller->auto_login = false;
  return controller;
}

class ScopedScadaSessionService {
 public:
  explicit ScopedScadaSessionService(scada::SessionService& session_service)
      : previous_{scada_session_service} {
    scada_session_service = &session_service;
  }

  ~ScopedScadaSessionService() { scada_session_service = previous_; }

 private:
  scada::SessionService* previous_ = nullptr;
};

TEST(LoginControllerTest, PersistsEnglishServerTypeAndHostKey) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  settings_store->SetString("ServerType", "Scada");
  settings_store->SetString("Host:Scada", "localhost");

  TestExecutor executor{true};
  StrictMock<MockDialogService> dialog_service;
  NullTransportFactory transport_factory;

  DataServicesContext services_context{.logger = {},
                                       .executor = executor,
                                       .transport_factory = transport_factory,
                                       .service_log_params = {}};

  TestLoginController controller{executor, std::move(services_context),
                                 dialog_service, settings_store};
  controller.completion_handler = [](DataServices) {};

  const int scada_index = FindServerTypeIndex("Scada");
  controller.SetServerTypeIndex(scada_index);
  controller.server_type_list[scada_index] = u"Телеконтроль";
  controller.server_host = "scada-host";
  controller.user_name = u"ivan";
  controller.user_list.clear();
  controller.auto_login = false;

  controller.CompleteLoginForTest("Scada");

  EXPECT_EQ(settings_store->GetString("ServerType"),
            std::optional<std::string>{"Scada"});
  EXPECT_EQ(settings_store->GetString("Host:Scada"),
            std::optional<std::string>{"scada-host"});
  EXPECT_NE(settings_store->GetString("ServerType"),
            std::optional<std::string>{"Telecontrol"});
}

TEST(LoginControllerTest, ReadsStoredEnglishServerTypeIntoSelectedIndex) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  settings_store->SetString("ServerType", "Scada");
  settings_store->SetString("Host:Scada", "scada-host");
  settings_store->SetString("Host:Vidicon", "vidicon-host");

  TestExecutor executor{true};
  StrictMock<MockDialogService> dialog_service;
  NullTransportFactory transport_factory;

  DataServicesContext services_context{.logger = {},
                                       .executor = executor,
                                       .transport_factory = transport_factory,
                                       .service_log_params = {}};

  TestLoginController controller{executor, std::move(services_context),
                                 dialog_service, settings_store};

  const int scada_index = FindServerTypeIndex("Scada");
  EXPECT_EQ(controller.server_type_index(), scada_index);
  EXPECT_EQ(controller.server_host, "scada-host");
}

// The session carries the language the client is displayed in, so
// server-supplied text — node display names above all — comes back in it
// rather than in whatever language the configuration was authored in. OPC UA
// Part 4 §5.4 Locale Negotiation,
// https://reference.opcfoundation.org/Core/Part4/v105/docs/5.4
//
// This is the one link in that chain with nothing else behind it: the wire and
// the server are covered by SessionProxyTest and the framework suites, and
// `UiLocaleName()` by its own tests, but the controller putting one into the
// other is a plain pass-through that only a test can hold in place.
TEST(LoginControllerTest, ConnectCarriesTheUiLanguageAsTheSessionLocale) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  StrictMock<scada::MockSessionService> session_service;
  ScopedScadaSessionService scoped_session_service{session_service};
  NullTransportFactory transport_factory;
  DeferredStatus connect;

  EXPECT_CALL(session_service, ConnectStatus(_))
      .WillOnce([executor, &connect](
                    scada::SessionConnectParams params) -> scada::CoStatus {
        // Exactly the UI language, most preferred and alone: this client shows
        // one language at a time, so it asks for one.
        EXPECT_EQ(std::vector<std::string>{UiLocaleName()}, params.locale_ids);
        co_return co_await connect.Wait(executor);
      });

  auto controller = CreateController(executor, dialog_service, settings_store,
                                     transport_factory);
  controller->completion_handler = [](DataServices) {};
  controller->Login();
  Drain(executor);
  connect.Resolve();
  Drain(executor);
}

TEST(LoginControllerTest, LoginCompletesAfterSessionConnect) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  StrictMock<scada::MockSessionService> session_service;
  ScopedScadaSessionService scoped_session_service{session_service};
  NullTransportFactory transport_factory;
  DeferredStatus connect;
  bool completed = false;

  EXPECT_CALL(session_service, ConnectStatus(_))
      .WillOnce([executor, &connect](
                    scada::SessionConnectParams params) -> scada::CoStatus {
        EXPECT_EQ(params.host, "scada-host");
        EXPECT_EQ(params.user_name, u"ivan");
        EXPECT_EQ(params.password, u"secret");
        EXPECT_FALSE(params.allow_remote_logoff);
        co_return co_await connect.Wait(executor);
      });

  auto controller = CreateController(executor, dialog_service, settings_store,
                                     transport_factory);
  controller->completion_handler = [&](DataServices services) {
    completed = true;
    EXPECT_EQ(services.session_service_.get(), &session_service);
  };

  controller->Login();
  Drain(executor);
  EXPECT_FALSE(completed);

  connect.Resolve();
  Drain(executor);

  EXPECT_TRUE(completed);
  EXPECT_EQ(settings_store->GetString16("User"),
            std::optional<std::u16string>{u"ivan"});
}

// Regression test: the OPC UA backend's default address is a full URL,
// `opc.tcp://localhost:4840`, and the login put it into `host`, which
// ClientSession prefixes with `opc.tcp://` again -- an endpoint the URL parser
// rejects. One full URL now reaches the session as its connection string.
TEST(LoginControllerTest, AFullOpcUaUrlIsDialledAsIs) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  StrictMock<scada::MockSessionService> session_service;
  ScopedScadaSessionService scoped_session_service{session_service};
  NullTransportFactory transport_factory;
  DeferredStatus connect;
  std::optional<scada::SessionConnectParams> seen;
  bool completed = false;

  EXPECT_CALL(session_service, ConnectStatus(_))
      .WillOnce(
          [executor, &connect, &seen](scada::SessionConnectParams params) {
            seen = params;
            return connect.Wait(executor);
          });

  auto controller = CreateController(executor, dialog_service, settings_store,
                                     transport_factory);
  controller->server_host = " opc.tcp://ua-host:4840 ";
  controller->completion_handler = [&](DataServices) { completed = true; };

  controller->Login();
  Drain(executor);
  connect.Resolve();
  Drain(executor);

  EXPECT_TRUE(completed);
  ASSERT_TRUE(seen.has_value());
  EXPECT_EQ(seen->host, "");
  EXPECT_EQ(seen->connection_string, "opc.tcp://ua-host:4840");
}

// Regression test: the auto-login info prompt used to be built by an
// immediately-invoked capturing lambda coroutine whose temporary closure died
// before the awaitable was awaited inside CompleteLoginAsync, so resuming it
// read dead stack memory. The prompt awaitable must survive until the spawned
// completion coroutine awaits it, and completion must wait for the prompt.
TEST(LoginControllerTest, AutoLoginShowsInfoMessageBeforeCompletion) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  StrictMock<scada::MockSessionService> session_service;
  ScopedScadaSessionService scoped_session_service{session_service};
  NullTransportFactory transport_factory;
  DeferredStatus connect;
  DeferredValue<MessageBoxResult> auto_login_message;
  bool completed = false;

  EXPECT_CALL(session_service, ConnectStatus(_))
      .WillOnce(
          [executor, &connect](scada::SessionConnectParams) -> scada::CoStatus {
            co_return co_await connect.Wait(executor);
          });
  EXPECT_CALL(dialog_service,
              RunMessageBox(/*message=*/_, /*title=*/_, MessageBoxMode::Info))
      .WillOnce([executor, &auto_login_message](
                    std::u16string_view, std::u16string_view,
                    MessageBoxMode) -> Awaitable<MessageBoxResult> {
        co_return co_await auto_login_message.Wait(executor);
      });

  auto controller = CreateController(executor, dialog_service, settings_store,
                                     transport_factory);
  // The constructor sets login_message_ = true because the stored AutoLogin
  // flag is false; enabling auto_login here selects the prompt path.
  controller->auto_login = true;
  controller->completion_handler = [&](DataServices) { completed = true; };

  controller->Login();
  Drain(executor);
  connect.Resolve();
  // Scribble between task batches: the prompt awaitable is built in
  // OnLoginCompleted but first awaited in a later batch, so it must not
  // reference anything on OnLoginCompleted's stack.
  DrainWithStackScribble(executor);

  EXPECT_FALSE(completed);

  auto_login_message.Resolve(MessageBoxResult::Ok);
  Drain(executor);

  EXPECT_TRUE(completed);
}

TEST(LoginControllerTest, FailedLoginReportsErrorAfterMessageBox) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  StrictMock<scada::MockSessionService> session_service;
  ScopedScadaSessionService scoped_session_service{session_service};
  NullTransportFactory transport_factory;
  DeferredStatus connect;
  DeferredValue<MessageBoxResult> error_message;
  bool error_reported = false;

  EXPECT_CALL(session_service, ConnectStatus(_))
      .WillOnce(
          [executor, &connect](scada::SessionConnectParams) -> scada::CoStatus {
            co_return co_await connect.Wait(executor);
          });
  EXPECT_CALL(dialog_service,
              RunMessageBox(/*message=*/_, /*title=*/_, MessageBoxMode::Error))
      .WillOnce([executor, &error_message](
                    std::u16string_view, std::u16string_view,
                    MessageBoxMode) -> Awaitable<MessageBoxResult> {
        co_return co_await error_message.Wait(executor);
      });

  auto controller = CreateController(executor, dialog_service, settings_store,
                                     transport_factory);
  controller->error_handler = [&] { error_reported = true; };

  controller->Login();
  Drain(executor);
  connect.Resolve(scada::StatusCode::Bad);
  Drain(executor);

  EXPECT_FALSE(error_reported);

  error_message.Resolve(MessageBoxResult::Ok);
  Drain(executor);

  EXPECT_TRUE(error_reported);
}

// Default No: accepting cuts off the other desk's session, so a stray Enter at
// shift change must decline (backlog 1099).
TEST(LoginControllerTest, ForceLogoffPromptRetriesConnectWhenAccepted) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  StrictMock<scada::MockSessionService> session_service;
  ScopedScadaSessionService scoped_session_service{session_service};
  NullTransportFactory transport_factory;
  DeferredStatus first_connect;
  DeferredStatus second_connect;
  DeferredValue<MessageBoxResult> force_logoff_message;
  bool completed = false;

  EXPECT_CALL(session_service, ConnectStatus(_))
      .WillOnce([executor, &first_connect](
                    scada::SessionConnectParams params) -> scada::CoStatus {
        EXPECT_FALSE(params.allow_remote_logoff);
        co_return co_await first_connect.Wait(executor);
      })
      .WillOnce([executor, &second_connect](
                    scada::SessionConnectParams params) -> scada::CoStatus {
        EXPECT_TRUE(params.allow_remote_logoff);
        co_return co_await second_connect.Wait(executor);
      });
  EXPECT_CALL(dialog_service,
              RunMessageBox(/*message=*/_, /*title=*/_,
                            MessageBoxMode::QuestionYesNoDefaultNo))
      .WillOnce([executor, &force_logoff_message](
                    std::u16string_view, std::u16string_view,
                    MessageBoxMode) -> Awaitable<MessageBoxResult> {
        co_return co_await force_logoff_message.Wait(executor);
      });

  auto controller = CreateController(executor, dialog_service, settings_store,
                                     transport_factory);
  controller->completion_handler = [&](DataServices) { completed = true; };

  controller->Login();
  Drain(executor);
  first_connect.Resolve(scada::StatusCode::Bad_UserIsAlreadyLoggedOn);
  Drain(executor);

  force_logoff_message.Resolve(MessageBoxResult::Yes);
  Drain(executor);
  EXPECT_FALSE(completed);

  second_connect.Resolve();
  Drain(executor);

  EXPECT_TRUE(completed);
}

TEST(LoginControllerTest, DestroyedControllerDropsPendingConnectCompletion) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  StrictMock<scada::MockSessionService> session_service;
  ScopedScadaSessionService scoped_session_service{session_service};
  NullTransportFactory transport_factory;
  DeferredStatus connect;
  bool completed = false;

  EXPECT_CALL(session_service, ConnectStatus(_))
      .WillOnce(
          [executor, &connect](scada::SessionConnectParams) -> scada::CoStatus {
            co_return co_await connect.Wait(executor);
          });

  auto controller = CreateController(executor, dialog_service, settings_store,
                                     transport_factory);
  controller->completion_handler = [&](DataServices) { completed = true; };

  controller->Login();
  Drain(executor);
  controller.reset();

  connect.Resolve();
  Drain(executor);

  EXPECT_FALSE(completed);
}

// A secured connect refused for an untrusted server certificate asks the user,
// showing the fingerprint, and on Yes moves the certificate to trusted/ and
// connects again (docs/ops/demo-opcua-exposure.md §8.8).
TEST(LoginControllerTest, UntrustedServerCertificateIsTrustedOnYes) {
  scada::ScopedTempDir pki_dir{"login_pki"};
  auto settings_store = std::make_shared<MemorySettingsStore>();
  settings_store->Write("OpcUaPkiDirectory", pki_dir.path().string());
  const opcua::ApplicationPki pki{pki_dir.path()};
  const auto fingerprint =
      PlaceCertificate(pki.rejected_dir(), "server.pem", "scada-host");

  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  StrictMock<scada::MockSessionService> session_service;
  ScopedScadaSessionService scoped_session_service{session_service};
  NullTransportFactory transport_factory;
  DeferredStatus first_connect;
  DeferredStatus second_connect;
  DeferredValue<MessageBoxResult> trust_prompt;
  std::u16string prompt_text;
  bool completed = false;

  EXPECT_CALL(session_service, ConnectStatus(_))
      .WillOnce([executor, &first_connect](
                    scada::SessionConnectParams) -> scada::CoStatus {
        co_return co_await first_connect.Wait(executor);
      })
      .WillOnce([executor, &second_connect](
                    scada::SessionConnectParams) -> scada::CoStatus {
        co_return co_await second_connect.Wait(executor);
      });
  EXPECT_CALL(dialog_service, RunMessageBox(/*message=*/_, /*title=*/_,
                                            MessageBoxMode::QuestionYesNo))
      // A plain lambda, not a coroutine: `message` views the caller's string,
      // which is gone by the time a lazy coroutine body would first run.
      .WillOnce([executor, &trust_prompt, &prompt_text](
                    std::u16string_view message, std::u16string_view,
                    MessageBoxMode) {
        prompt_text = message;
        return trust_prompt.Wait(executor);
      });

  auto controller = CreateController(executor, dialog_service, settings_store,
                                     transport_factory);
  controller->completion_handler = [&](DataServices) { completed = true; };

  controller->Login();
  Drain(executor);
  first_connect.Resolve(scada::StatusCode::Bad_CertificateUntrusted);
  Drain(executor);

  EXPECT_NE(prompt_text.find(ToString16(scada::ToLocalizedText(fingerprint))),
            std::u16string::npos);
  EXPECT_EQ(prompt_text.find(u"DIFFERENT"), std::u16string::npos);

  trust_prompt.Resolve(MessageBoxResult::Yes);
  Drain(executor);
  EXPECT_TRUE(std::filesystem::exists(pki.trusted_dir() / "server.pem"));
  EXPECT_FALSE(std::filesystem::exists(pki.rejected_dir() / "server.pem"));

  second_connect.Resolve();
  Drain(executor);
  EXPECT_TRUE(completed);
}

TEST(LoginControllerTest, DecliningAnUntrustedCertificateTrustsNothing) {
  scada::ScopedTempDir pki_dir{"login_pki"};
  auto settings_store = std::make_shared<MemorySettingsStore>();
  settings_store->Write("OpcUaPkiDirectory", pki_dir.path().string());
  const opcua::ApplicationPki pki{pki_dir.path()};
  PlaceCertificate(pki.rejected_dir(), "server.pem", "scada-host");

  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  StrictMock<scada::MockSessionService> session_service;
  ScopedScadaSessionService scoped_session_service{session_service};
  NullTransportFactory transport_factory;
  bool error_reported = false;

  EXPECT_CALL(session_service, ConnectStatus(_))
      .WillOnce([](scada::SessionConnectParams) -> scada::CoStatus {
        co_return scada::StatusCode::Bad_CertificateUntrusted;
      });
  EXPECT_CALL(dialog_service, RunMessageBox(/*message=*/_, /*title=*/_,
                                            MessageBoxMode::QuestionYesNo))
      .WillOnce([](std::u16string_view, std::u16string_view,
                   MessageBoxMode) -> Awaitable<MessageBoxResult> {
        co_return MessageBoxResult::No;
      });

  auto controller = CreateController(executor, dialog_service, settings_store,
                                     transport_factory);
  controller->error_handler = [&] { error_reported = true; };

  controller->Login();
  Drain(executor);

  EXPECT_TRUE(error_reported);
  EXPECT_TRUE(std::filesystem::exists(pki.rejected_dir() / "server.pem"));
  EXPECT_FALSE(std::filesystem::exists(pki.trusted_dir() / "server.pem"));
}

// A different certificate for a host already trusted is the shape of a man in
// the middle; the prompt says so rather than asking the first-meeting question.
// A changed certificate may be an interception, so its prompt defaults to No
// (backlog 1099); a first-seen one keeps the plain question.
TEST(LoginControllerTest, ChangedServerCertificateIsWarnedAbout) {
  scada::ScopedTempDir pki_dir{"login_pki"};
  auto settings_store = std::make_shared<MemorySettingsStore>();
  settings_store->Write("OpcUaPkiDirectory", pki_dir.path().string());
  const opcua::ApplicationPki pki{pki_dir.path()};
  PlaceCertificate(pki.trusted_dir(), "old.pem", "scada-host");
  PlaceCertificate(pki.rejected_dir(), "new.pem", "scada-host");

  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  StrictMock<scada::MockSessionService> session_service;
  ScopedScadaSessionService scoped_session_service{session_service};
  NullTransportFactory transport_factory;
  std::u16string prompt_text;

  EXPECT_CALL(session_service, ConnectStatus(_))
      .WillOnce([](scada::SessionConnectParams) -> scada::CoStatus {
        co_return scada::StatusCode::Bad_CertificateUntrusted;
      });
  EXPECT_CALL(dialog_service,
              RunMessageBox(/*message=*/_, /*title=*/_,
                            MessageBoxMode::QuestionYesNoDefaultNo))
      .WillOnce([&prompt_text](std::u16string_view message, std::u16string_view,
                               MessageBoxMode) {
        prompt_text = message;  // Eagerly; see the test above.
        return [](MessageBoxResult result) -> Awaitable<MessageBoxResult> {
          co_return result;
        }(MessageBoxResult::No);
      });

  auto controller = CreateController(executor, dialog_service, settings_store,
                                     transport_factory);
  controller->error_handler = [] {};
  controller->Login();
  Drain(executor);

  EXPECT_NE(prompt_text.find(u"DIFFERENT"), std::u16string::npos);
}

// A secured mode always carries this client's trust list, and its own
// certificate when the user configured none: before, the client trusted
// whatever certificate discovery returned.
TEST(LoginControllerTest, SecuredModesAuthenticateTheServer) {
  scada::ScopedTempDir pki_dir{"login_pki"};
  auto settings_store = std::make_shared<MemorySettingsStore>();
  settings_store->Write("OpcUaPkiDirectory", pki_dir.path().string());
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  NullTransportFactory transport_factory;
  auto controller = CreateController(executor, dialog_service, settings_store,
                                     transport_factory);
  const opcua::ApplicationPki pki{pki_dir.path()};

  controller->security_mode_index = 0;
  EXPECT_FALSE(controller->MakeSecuritySettings().has_trust_store());

  for (int mode : {1, 2}) {
    controller->security_mode_index = mode;
    const auto settings = controller->MakeSecuritySettings();
    EXPECT_EQ(settings.trusted_certificates_dir, pki.trusted_dir().string());
    EXPECT_EQ(settings.rejected_certificates_dir, pki.rejected_dir().string());
    EXPECT_EQ(settings.client_certificate_path, pki.own_certificate().string());
    EXPECT_EQ(settings.client_private_key_path, pki.own_private_key().string());
  }

  controller->client_certificate_path = "/mine.pem";
  controller->client_private_key_path = "/mine.key";
  EXPECT_EQ(controller->MakeSecuritySettings().client_certificate_path,
            "/mine.pem");
}

// Backlog 934: a stored automatic login submits itself at application start
// and nowhere else. Connecting again after «Отключиться от сервера» is a
// handover between operators, and must wait for the next one; the stored
// setting survives, so the next start still signs in automatically.
TEST(LoginControllerTest, AutoLoginSubmitsOnlyAtStartup) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  auto secret_store = std::make_shared<MemorySecretStore>();
  settings_store->SetBool("AutoLogin", true);
  secret_store->Write("Password", u"secret");
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  NullTransportFactory transport_factory;

  auto at_reconnect = std::make_shared<TestLoginController>(
      executor, MakeServicesContext(executor, transport_factory),
      dialog_service, settings_store, secret_store);
  EXPECT_FALSE(at_reconnect->ShouldAutoSubmit(/*at_startup=*/false,
                                              /*bypass_held=*/false));
  EXPECT_TRUE(at_reconnect->auto_login) << "the stored setting is kept";

  auto at_startup = std::make_shared<TestLoginController>(
      executor, MakeServicesContext(executor, transport_factory),
      dialog_service, settings_store, secret_store);
  EXPECT_EQ(at_startup->password, u"secret");
  EXPECT_TRUE(at_startup->ShouldAutoSubmit(/*at_startup=*/true,
                                           /*bypass_held=*/false));
}

// A shared control-room console must always ask who is signing in (decided
// 2026-11-28): the station policy turns automatic sign-in off, nothing
// auto-submits, and a password stored for it is forgotten.
TEST(LoginControllerTest, StationPolicyForbidsAutoLoginAndForgetsThePassword) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  auto secret_store = std::make_shared<MemorySecretStore>();
  auto policy_store = std::make_shared<MemorySettingsStore>();
  settings_store->SetBool("AutoLogin", true);
  secret_store->Write("Password", u"secret");
  policy_store->SetBool("DisableAutoLogin", true);
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  NullTransportFactory transport_factory;

  TestLoginController controller{
      executor,       MakeServicesContext(executor, transport_factory),
      dialog_service, settings_store,
      secret_store,   policy_store};

  EXPECT_FALSE(controller.auto_login_allowed);
  EXPECT_FALSE(controller.auto_login);
  EXPECT_TRUE(controller.password.empty());
  EXPECT_FALSE(controller.ShouldAutoSubmit(/*at_startup=*/true,
                                           /*bypass_held=*/false));
  EXPECT_EQ(secret_store->Read("Password"), std::nullopt);
  EXPECT_EQ(settings_store->GetBool("AutoLogin"), std::optional{false});

  // A sign-in on that station stores no password, whatever the checkbox said.
  controller.completion_handler = [](DataServices) {};
  controller.auto_login = true;
  controller.password = u"typed";
  controller.CompleteLoginForTest("Scada");
  Drain(executor);
  EXPECT_EQ(secret_store->Read("Password"), std::nullopt);
}

// Without the policy, nothing changes: the stored setting still signs in.
TEST(LoginControllerTest, NoStationPolicyKeepsAutoLogin) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  auto secret_store = std::make_shared<MemorySecretStore>();
  settings_store->SetBool("AutoLogin", true);
  secret_store->Write("Password", u"secret");
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  NullTransportFactory transport_factory;

  TestLoginController controller{
      executor,       MakeServicesContext(executor, transport_factory),
      dialog_service, settings_store,
      secret_store,   std::make_shared<MemorySettingsStore>()};

  EXPECT_TRUE(controller.auto_login_allowed);
  EXPECT_TRUE(controller.ShouldAutoSubmit(/*at_startup=*/true,
                                          /*bypass_held=*/false));
}

// The hold-a-key escape at start (Ctrl, Option on macOS) turns automatic login
// off, and the sign-in that follows saves it off and forgets the password.
TEST(LoginControllerTest, BypassKeyTurnsAutoLoginOff) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  auto secret_store = std::make_shared<MemorySecretStore>();
  settings_store->SetBool("AutoLogin", true);
  secret_store->Write("Password", u"secret");
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  NullTransportFactory transport_factory;

  TestLoginController controller{
      executor, MakeServicesContext(executor, transport_factory),
      dialog_service, settings_store, secret_store};
  controller.completion_handler = [](DataServices) {};
  EXPECT_FALSE(controller.ShouldAutoSubmit(/*at_startup=*/true,
                                           /*bypass_held=*/true));
  EXPECT_FALSE(controller.auto_login);

  controller.CompleteLoginForTest("Scada");
  Drain(executor);

  EXPECT_EQ(settings_store->GetBool("AutoLogin"), std::optional{false});
  EXPECT_EQ(secret_store->Read("Password"), std::nullopt);
  EXPECT_EQ(settings_store->GetString16("Password"), std::nullopt);
}

// Backlog 924's second half: unticking automatic login forgets the stored
// password instead of keeping it for whoever ticks the box next.
TEST(LoginControllerTest, ClearingAutoLoginForgetsThePassword) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  auto secret_store = std::make_shared<MemorySecretStore>();
  settings_store->SetBool("AutoLogin", true);
  secret_store->Write("Password", u"old-secret");
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  NullTransportFactory transport_factory;
  auto controller = CreateController(executor, dialog_service, settings_store,
                                     transport_factory, secret_store);
  controller->completion_handler = [](DataServices) {};
  controller->auto_login = false;

  controller->CompleteLoginForTest("Scada");
  Drain(executor);

  EXPECT_EQ(secret_store->Read("Password"), std::nullopt);
  EXPECT_EQ(settings_store->GetString16("Password"), std::nullopt);
}

// Backlog 1030: the automatic-login password goes to the secret store (DPAPI,
// the Keychain), never into the plain settings.
TEST(LoginControllerTest, AutoLoginStoresThePasswordOnlyInTheSecretStore) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  // Already on, so the first-use explanation is not shown.
  settings_store->SetBool("AutoLogin", true);
  auto secret_store = std::make_shared<MemorySecretStore>();
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  NullTransportFactory transport_factory;
  auto controller = CreateController(executor, dialog_service, settings_store,
                                     transport_factory, secret_store);
  controller->completion_handler = [](DataServices) {};
  controller->auto_login = true;
  controller->password = u"new-secret";

  controller->CompleteLoginForTest("Scada");
  Drain(executor);

  EXPECT_EQ(secret_store->Read("Password"),
            std::optional<std::u16string>{u"new-secret"});
  EXPECT_EQ(settings_store->GetString16("Password"), std::nullopt);
  EXPECT_EQ(settings_store->GetBool("AutoLogin"), std::optional{true});
}

// Backlog 1030: a password an older release left in the clear is moved on
// first read -- stored protected, then erased from the settings -- and the
// automatic login it belongs to keeps working.
TEST(LoginControllerTest, PlainPasswordIsMigratedOnFirstRead) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  auto secret_store = std::make_shared<MemorySecretStore>();
  settings_store->SetBool("AutoLogin", true);
  settings_store->SetString16("Password", u"legacy-secret");
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  NullTransportFactory transport_factory;

  auto controller = std::make_shared<TestLoginController>(
      executor, MakeServicesContext(executor, transport_factory),
      dialog_service, settings_store, secret_store);

  EXPECT_EQ(controller->password, u"legacy-secret");
  EXPECT_EQ(secret_store->Read("Password"),
            std::optional<std::u16string>{u"legacy-secret"});
  EXPECT_EQ(settings_store->GetString16("Password"), std::nullopt);
  EXPECT_TRUE(controller->ShouldAutoSubmit(/*at_startup=*/true,
                                           /*bypass_held=*/false));
}

// When the secret cannot be stored protected, the plain value is not erased:
// an upgrade must never cost the operator a working automatic login. It is
// moved the next time protection works.
TEST(LoginControllerTest, PlainPasswordIsKeptWhenItCannotBeProtected) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  auto secret_store = std::make_shared<MemorySecretStore>();
  secret_store->set_writable(false);
  settings_store->SetBool("AutoLogin", true);
  settings_store->SetString16("Password", u"legacy-secret");
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  NullTransportFactory transport_factory;

  auto controller = std::make_shared<TestLoginController>(
      executor, MakeServicesContext(executor, transport_factory),
      dialog_service, settings_store, secret_store);

  EXPECT_EQ(controller->password, u"legacy-secret");
  EXPECT_EQ(settings_store->GetString16("Password"),
            std::optional<std::u16string>{u"legacy-secret"});
}

// A stored secret wins over a stale plain value, and the plain one is erased
// on the next successful sign-in rather than left behind.
TEST(LoginControllerTest, SecretStoreWinsAndStalePlainValueIsErased) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  auto secret_store = std::make_shared<MemorySecretStore>();
  settings_store->SetBool("AutoLogin", true);
  settings_store->SetString16("Password", u"stale");
  secret_store->Write("Password", u"current");
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  NullTransportFactory transport_factory;

  TestLoginController controller{
      executor, MakeServicesContext(executor, transport_factory),
      dialog_service, settings_store, secret_store};
  EXPECT_EQ(controller.password, u"current");

  controller.completion_handler = [](DataServices) {};
  controller.auto_login = true;
  controller.SetServerTypeIndex(FindServerTypeIndex("Scada"));
  controller.CompleteLoginForTest("Scada");
  Drain(executor);

  EXPECT_EQ(settings_store->GetString16("Password"), std::nullopt);
  EXPECT_EQ(secret_store->Read("Password"),
            std::optional<std::u16string>{u"current"});
}

// The migration's erase must reach the disk on macOS, where the settings are
// a JSON file: an erase that only dropped the value in memory would leave the
// plain password in the file for the next start to migrate again.
TEST(LoginControllerTest, FileSettingsEraseIsPersisted) {
  scada::ScopedTempDir temp_dir{"login_settings"};
  const std::filesystem::path path = temp_dir.path() / "settings.json";
  {
    FileSettingsStore store{path};
    ASSERT_TRUE(store.Write("Password", std::u16string_view{u"legacy"}));
    ASSERT_TRUE(store.Write("User", std::u16string_view{u"ivan"}));
    ASSERT_TRUE(store.Erase("Password"));
    EXPECT_TRUE(store.Erase("Password")) << "erasing nothing succeeds";
  }
  FileSettingsStore reloaded{path};
  EXPECT_EQ(reloaded.ReadString16("Password"), u"");
  EXPECT_EQ(reloaded.ReadString16("User"), u"ivan");
  std::ifstream file{path};
  const std::string content{std::istreambuf_iterator<char>{file},
                            std::istreambuf_iterator<char>{}};
  EXPECT_EQ(content.find("legacy"), std::string::npos);
}

// An injected settings store keeps the password in the clear in that store,
// as the E2E suite's test-settings file always has, unless a secret store is
// injected too: no harness ever reaches the operator's real secret, and a
// relaunch against the same file still signs in automatically.
TEST(LoginControllerTest, InjectedSettingsKeepThePasswordInThoseSettings) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  settings_store->SetBool("AutoLogin", true);
  settings_store->SetString16("Password", u"harness-secret");
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  NullTransportFactory transport_factory;

  auto first = std::make_shared<TestLoginController>(
      executor, MakeServicesContext(executor, transport_factory),
      dialog_service, settings_store);
  EXPECT_EQ(first->password, u"harness-secret");
  first->completion_handler = [](DataServices) {};
  first->CompleteLoginForTest("Scada");
  Drain(executor);

  EXPECT_EQ(settings_store->GetString16("Password"),
            std::optional<std::u16string>{u"harness-secret"});
  auto second = std::make_shared<TestLoginController>(
      executor, MakeServicesContext(executor, transport_factory),
      dialog_service, settings_store);
  EXPECT_EQ(second->password, u"harness-secret");
}

// Cancelling a sign-in in progress — an automatic login the operator wants to
// stop — drops its result, and a session that opened anyway is closed rather
// than left signed in as the previous operator.
TEST(LoginControllerTest, CancelledLoginIgnoresItsResultAndDisconnects) {
  auto settings_store = std::make_shared<MemorySettingsStore>();
  TestExecutor executor;
  StrictMock<MockDialogService> dialog_service;
  StrictMock<scada::MockSessionService> session_service;
  ScopedScadaSessionService scoped_session_service{session_service};
  NullTransportFactory transport_factory;
  DeferredStatus connect;
  bool completed = false;
  bool failed = false;

  EXPECT_CALL(session_service, ConnectStatus(_))
      .WillOnce(
          [executor, &connect](scada::SessionConnectParams) -> scada::CoStatus {
            co_return co_await connect.Wait(executor);
          });
  EXPECT_CALL(session_service, Disconnect());

  auto controller = CreateController(executor, dialog_service, settings_store,
                                     transport_factory);
  controller->completion_handler = [&](DataServices) { completed = true; };
  controller->error_handler = [&] { failed = true; };

  controller->Login();
  Drain(executor);
  EXPECT_TRUE(controller->login_in_progress());

  controller->CancelLogin();
  EXPECT_FALSE(controller->login_in_progress());

  connect.Resolve(scada::StatusCode::Good);
  Drain(executor);

  EXPECT_FALSE(completed);
  EXPECT_FALSE(failed);
  EXPECT_EQ(settings_store->GetString16("User"), std::nullopt)
      << "a cancelled sign-in must not be remembered as a successful one";
}

}  // namespace
