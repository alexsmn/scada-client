#include "client_application.h"

#include "address_space/address_space_util.h"
#include "address_space/node_utils.h"
#include "address_space/object.h"
#include "address_space/test/scada_test_address_space.h"
#include "address_space/variable.h"
#include "aui/dialog_service_mock.h"
#include "aui/qt/dialog_service_impl_qt.h"
#include "aui/qt/message_loop_qt.h"
#include "aui/test/app_environment.h"
#include "base/async_completion.h"
#include "base/awaitable.h"
#include "base/client_paths.h"
#include "base/test/scoped_path_override.h"
#include "controller/controller_registry.h"
#include "core/global_command_context.h"
#include "events/alarm_set.h"
#include "events/local_events.h"
#include "main_window/event_dispatcher.h"
#include "main_window/main_window.h"
#include "main_window/main_window_manager.h"
#include "main_window/opened_view/opened_view.h"
#include "model/security_node_ids.h"
#include "node_service/node_service.h"
#include "node_service/test/create_test_node_service.h"
#include "profile/profile.h"
#include "profile/profile_envelope.h"
#include "resources/common_resources.h"
#include "scada/method_service_mock.h"
#include "scada/monitoring_parameters.h"
#include "scada/read_value_id.h"
#include "scada/services_mock.h"
#include "services/speech_service_impl.h"
#include "services/task_manager.h"
#include "timed_data/base_timed_data.h"
#include "timed_data/timed_data_service.h"
#include "timed_data/timed_data_spec.h"

#include <QAbstractItemModel>
#include <QApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QLineEdit>
#include <QRect>
#include <QTreeView>
#include <boost/asio/io_context.hpp>
#include <gmock/gmock.h>

#include <algorithm>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string_view>
#include <vector>

using namespace ::testing;
using namespace std::chrono_literals;

namespace {

// Intentionally skip "Modus" and "Web", since they create an ActiveX control.
static constexpr std::string_view kKnownWindowTypes[] = {
    "CusTable", "Event",        "EventJournal", "Favorites", "FileSystemView",
    "Graph",    "Log",          "NewProps",     "Nodes",     "Params",
    "Struct",   "Subsystems",   "Summ",         "Table",     "TableEditor",
    "TimeVal",  "Transmission", "Users"};

Page MakeKnownWindowsPage() {
  Page page;

  for (std::string_view type : kKnownWindowTypes) {
    page.AddWindow(WindowDefinition{type});
  }

  return page;
}

std::shared_ptr<NodeService> MakeClientTestNodeService(
    AddressSpaceImpl& address_space) {
  address_space.AddStaticNode<scada::GenericVariable>(
      scada::NodeId{1, 1}, "TestNode", u"TestNode",
      scada::AsDataType(*address_space.GetNode(scada::id::String)));
  scada::AddReference(address_space, scada::id::HasTypeDefinition,
                      scada::NodeId{1, 1}, scada::id::BaseVariableType);
  scada::AddReference(address_space, scada::id::Organizes,
                      scada::id::ObjectsFolder, scada::NodeId{1, 1});
  return node_service::test::CreateTestNodeService(address_space);
}

ClientApplicationModuleConfigurator MakeUnitTestModules() {
  auto modules = ClientApplicationModules{};
  modules.modus = false;
  modules.vidicon = false;
  return MakeDefaultClientApplicationModules(modules);
}

void PumpClientApplicationTestEvents(
    boost::asio::io_context& io_context,
    QEventLoop::ProcessEventsFlags flags = QEventLoop::WaitForMoreEvents,
    int max_time_ms = -1) {
  io_context.poll();
  if (max_time_ms >= 0) {
    QApplication::processEvents(flags, max_time_ms);
  } else {
    QApplication::processEvents(flags);
  }
}

template <class T>
struct AwaitableResult {
  std::optional<T> value;
  std::exception_ptr error;
  bool done = false;
};

template <>
struct AwaitableResult<void> {
  std::exception_ptr error;
  bool done = false;
};

template <class T>
std::shared_ptr<AwaitableResult<T>> StartClientApplicationAwaitable(
    AnyExecutor executor,
    Awaitable<T> awaitable) {
  auto result = std::make_shared<AwaitableResult<T>>();
  CoSpawn(
      std::move(executor),
      [result, awaitable = std::move(awaitable)]() mutable -> Awaitable<void> {
        try {
          if constexpr (std::is_void_v<T>) {
            co_await std::move(awaitable);
          } else {
            result->value.emplace(co_await std::move(awaitable));
          }
        } catch (...) {
          result->error = std::current_exception();
        }
        result->done = true;
      });
  return result;
}

template <class T>
bool IsReady(const std::shared_ptr<AwaitableResult<T>>& pending) {
  return pending->done;
}

template <class T>
T WaitForClientApplicationAwaitable(
    boost::asio::io_context& io_context,
    const std::shared_ptr<AwaitableResult<T>>& pending) {
  while (!IsReady(pending)) {
    PumpClientApplicationTestEvents(io_context);
  }

  if (pending->error) {
    std::rethrow_exception(pending->error);
  }
  if constexpr (!std::is_void_v<T>) {
    return std::move(*pending->value);
  }
}

class FixedValueTimedData final : public BaseTimedData {
 public:
  explicit FixedValueTimedData(scada::DataValue value) { UpdateCurrent(value); }

  std::string GetFormula(bool aliases) const override { return "fixed"; }
  scada::LocalizedText GetTitle() const override { return u"fixed"; }
};

class FixedValueTimedDataService final : public TimedDataService {
 public:
  FixedValueTimedDataService(scada::NodeId node_id, scada::DataValue value)
      : node_id_{std::move(node_id)},
        timed_data_{std::make_shared<FixedValueTimedData>(std::move(value))} {}

  std::shared_ptr<TimedData> GetNodeTimedData(
      const scada::NodeId& node_id,
      const scada::AggregateFilter& aggregation) override {
    return node_id == node_id_ ? timed_data_ : nullptr;
  }

  std::shared_ptr<TimedData> GetFormulaTimedData(
      std::string_view formula,
      const scada::AggregateFilter& aggregation) override {
    return nullptr;
  }

 private:
  const scada::NodeId node_id_;
  const std::shared_ptr<TimedData> timed_data_;
};

}  // namespace

class ClientApplicationTestBase : public Test {
 public:
  ClientApplicationTestBase();

 protected:
  // Coroutine startup exceptions are captured by the spawned awaitable and
  // rethrown here after pumping the Qt/asio loops.
  template <class T>
  T Wait(Awaitable<T> pending) {
    return WaitForClientApplicationAwaitable(
        io_context_,
        StartClientApplicationAwaitable(executor_, std::move(pending)));
  }

  void Wait(Awaitable<void> pending) {
    WaitForClientApplicationAwaitable(
        io_context_,
        StartClientApplicationAwaitable(executor_, std::move(pending)));
  }

  template <class Predicate>
  bool WaitUntil(Predicate&& predicate, int timeout_ms = 5000) {
    QElapsedTimer timer;
    timer.start();
    while (!predicate()) {
      if (timer.elapsed() >= timeout_ms) {
        return false;
      }
      PumpClientApplicationTestEvents(io_context_, QEventLoop::AllEvents, 50);
    }
    return true;
  }

  boost::asio::io_context io_context_;
  AppEnvironment app_env_;
  AnyExecutor executor_ = MakeAnyExecutor(std::make_shared<MessageLoopQt>());
  scada_test::ScadaTestAddressSpace address_space_;
  std::shared_ptr<NodeService> node_service_override_ =
      MakeClientTestNodeService(address_space_);
  scada::MockServices services_;

  scada::base::ScopedPathOverride private_dir_override_{client::DIR_PRIVATE};

  NiceMock<MockFunction<Awaitable<std::optional<DataServices>>(
      DataServicesContext&& services_context,
      bool allow_auto_login)>>
      login_handler_;
};

// A login dialog the operator closed without signing in.
Awaitable<std::optional<DataServices>> MakeCanceledLogin() {
  co_return std::nullopt;
}

class ClientApplicationTest : public ClientApplicationTestBase {
 public:
  ClientApplicationTest();
  ~ClientApplicationTest();

 protected:
  void StartApp() { EXPECT_TRUE(Wait(app_.Start())); }

  // Answers `Cancel` unless a test stubs it, which declines a retry.
  NiceMock<MockDialogService> session_end_dialog_;

  ClientApplication app_{ClientApplicationContext{
      .executor_ = executor_,
      .login_handler_ = login_handler_.AsStdFunction(),
      .node_service_override_ = node_service_override_,
      .module_configurator_ = MakeUnitTestModules(),
      .session_end_dialog_service_ = &session_end_dialog_}};
};

ClientApplicationTestBase::ClientApplicationTestBase() {
  MainWindow::SetHideForTesting();
  EventDispatcher::SetSilentForTesting();
  Speech::SetSilentForTesting();

  ON_CALL(login_handler_, Call(/*services_context=*/_, /*allow_auto_login=*/_))
      .WillByDefault([this](DataServicesContext&&,
                            bool) -> Awaitable<std::optional<DataServices>> {
        co_return std::optional{
            DataServices::FromUnownedServices(services_.services())};
      });
}

ClientApplicationTest::ClientApplicationTest() = default;

ClientApplicationTest::~ClientApplicationTest() {
  Wait(app_.Quit());
}

// ShutdownStack is the teardown-callback utility used by ClientApplication.
// Test it directly so regressions in its LIFO behavior are caught without
// standing up the full application.

TEST(ShutdownStackTest, EmptyStackDestroysCleanly) {
  ShutdownStack stack;
}

TEST(ShutdownStackTest, RunsPushedActionsInLifoOrder) {
  std::vector<int> order;
  {
    ShutdownStack stack;
    stack.Push([&] { order.push_back(1); });
    stack.Push([&] { order.push_back(2); });
    stack.Push([&] { order.push_back(3); });
  }
  EXPECT_THAT(order, ElementsAre(3, 2, 1));
}

TEST(ShutdownStackTest, RunsSinglePushedAction) {
  bool ran = false;
  {
    ShutdownStack stack;
    stack.Push([&] { ran = true; });
  }
  EXPECT_TRUE(ran);
}

TEST_F(ClientApplicationTest, StartSaysThatTheLoginWasCanceled) {
  EXPECT_CALL(login_handler_,
              Call(/*services_context=*/_, /*allow_auto_login=*/_))
      .WillOnce([](DataServicesContext&&,
                   bool) -> Awaitable<std::optional<DataServices>> {
        co_return std::optional<DataServices>{};
      });

  auto started = app_.Start();
  EXPECT_FALSE(Wait(std::move(started)));
}

TEST_F(ClientApplicationTest, QuitAfterCanceledLoginResolves) {
  EXPECT_CALL(login_handler_,
              Call(/*services_context=*/_, /*allow_auto_login=*/_))
      .WillOnce([](DataServicesContext&&,
                   bool) -> Awaitable<std::optional<DataServices>> {
        co_return std::optional<DataServices>{};
      });

  auto started = app_.Start();
  EXPECT_FALSE(Wait(std::move(started)));
  EXPECT_NO_THROW(Wait(app_.Quit()));
}

TEST_F(ClientApplicationTest, RunWaitsUntilQuitCompletes) {
  auto running = app_.Run();
  auto running_result =
      StartClientApplicationAwaitable(executor_, std::move(running));
  EXPECT_FALSE(IsReady(running_result));

  Wait(app_.Quit());
  WaitForClientApplicationAwaitable(io_context_, running_result);

  EXPECT_NO_THROW(Wait(app_.Run()));
}

// Start() is coroutine-driven internally. Verify that a rejection from the
// login handler propagates out of the returned awaitable so upstream error
// handling still fires.
TEST_F(ClientApplicationTest, LoginHandlerRejectionPropagates) {
  struct MyError : std::runtime_error {
    MyError() : std::runtime_error{"boom"} {}
  };

  EXPECT_CALL(login_handler_,
              Call(/*services_context=*/_, /*allow_auto_login=*/_))
      .WillOnce([](DataServicesContext&&,
                   bool) -> Awaitable<std::optional<DataServices>> {
        throw MyError{};
        co_return std::optional<DataServices>{};
      });

  EXPECT_THROW(Wait(app_.Start()), MyError);
}

// PostLogin depends on login_handler_ resolving first. The coroutine-based
// Start() must still preserve that order: no module should exist before
// OnLoginCompleted runs. Verified by delaying the login coroutine and
// checking that app_.Start() stays pending until login resumes.
TEST_F(ClientApplicationTest, StartWaitsForLoginBeforePostLogin) {
  scada::base::AsyncCompletion pending_login{executor_};
  EXPECT_CALL(login_handler_,
              Call(/*services_context=*/_, /*allow_auto_login=*/_))
      .WillOnce([&](DataServicesContext&&,
                    bool) -> Awaitable<std::optional<DataServices>> {
        co_await pending_login.Wait();
        co_return std::optional{
            DataServices::FromUnownedServices(services_.services())};
      });

  auto started = StartClientApplicationAwaitable(executor_, app_.Start());

  // Pump the loop a few times — Start() must not resolve while login is
  // still pending.
  for (int i = 0; i < 5 && !IsReady(started); ++i) {
    PumpClientApplicationTestEvents(io_context_, QEventLoop::AllEvents, 10);
  }
  EXPECT_FALSE(IsReady(started));

  // Resolve the login and verify Start() now completes.
  pending_login.Complete();
  EXPECT_TRUE(WaitForClientApplicationAwaitable(io_context_, started));
}

// Backlog 934: only the sign-in at application start may be submitted by a
// stored automatic login. Signing out and connecting again is a handover
// between operators, so that dialog must wait for the next one.
TEST_F(ClientApplicationTest, OnlyTheStartupLoginAllowsAutoLogin) {
  EXPECT_CALL(login_handler_, Call(_, /*allow_auto_login=*/true));
  StartApp();
  Mock::VerifyAndClearExpectations(&login_handler_);

  bool explicit_login_asked = false;
  EXPECT_CALL(login_handler_, Call(_, /*allow_auto_login=*/false))
      .Times(2)
      .WillRepeatedly([&explicit_login_asked](DataServicesContext&&, bool) {
        explicit_login_asked = true;
        // Cancelled: the operator closes the dialog.
        return MakeCanceledLogin();
      });

  const auto& main_windows = app_.main_window_manager().main_windows();
  ASSERT_THAT(main_windows, SizeIs(1));
  MainWindow& main_window = main_windows.front();
  NiceMock<MockDialogService> dialog_service;
  const GlobalCommandContext context{.main_window = main_window,
                                     .dialog_service = dialog_service};

  // «Отключиться от сервера»...
  ASSERT_TRUE(app_.ExecuteGlobalCommandForTesting(ID_LOGOFF, context));
  ASSERT_TRUE(WaitUntil([&] { return explicit_login_asked; }));

  // ...and «Подключиться к серверу...».
  explicit_login_asked = false;
  ASSERT_TRUE(app_.ExecuteGlobalCommandForTesting(ID_LOGIN, context));
  ASSERT_TRUE(WaitUntil([&] { return explicit_login_asked; }));
}

Awaitable<MessageBoxResult> MakeMessageBoxAnswer(MessageBoxResult answer) {
  co_return answer;
}

// Backlog 924: a profile the server refused on quit used to be reported as a
// local event while the window that shows events was closing, so nobody saw
// it. It is now a modal question, and "Yes" tries again before the session
// closes; "No" lets the quit finish.
TEST_F(ClientApplicationTest, FailedProfileSaveOnQuitAsksAndRetries) {
  NiceMock<scada::MockMethodService> method_service;
  scada::services services = services_.services();
  services.method_service = &method_service;
  ON_CALL(login_handler_, Call(_, _))
      .WillByDefault([services](
                         DataServicesContext&&,
                         bool) -> Awaitable<std::optional<DataServices>> {
        co_return std::optional{DataServices::FromUnownedServices(services)};
      });
  ON_CALL(services_.session_service, GetUserId())
      .WillByDefault(Return(scada::NodeId{1, 100}));
  StartApp();

  int save_attempts = 0;
  EXPECT_CALL(
      method_service,
      Call(_, scada::NodeId{scada::security::id::UserType_SaveProfile}, _, _))
      .Times(2)
      .WillRepeatedly([&save_attempts](auto&&...) {
        ++save_attempts;
        return scada::MakeMethodCallResult(scada::StatusCode::Bad);
      });
  EXPECT_CALL(session_end_dialog_,
              RunMessageBox(_, _, MessageBoxMode::QuestionYesNo))
      .WillOnce(Return(ByMove(MakeMessageBoxAnswer(MessageBoxResult::Yes))))
      .WillOnce(Return(ByMove(MakeMessageBoxAnswer(MessageBoxResult::No))));

  Wait(app_.Quit());

  EXPECT_EQ(save_attempts, 2);
}

// A 2.5.7 Server has no SaveProfile: it refuses the method as an unknown node.
// That is not a save that might succeed on a retry, so quitting must not ask
// every operator, every time, whether to try again -- the local file is the
// profile there, as it was with the 2.5 Client.
TEST_F(ClientApplicationTest, ServerWithoutSaveProfileQuitsWithoutAsking) {
  NiceMock<scada::MockMethodService> method_service;
  scada::services services = services_.services();
  services.method_service = &method_service;
  ON_CALL(login_handler_, Call(_, _))
      .WillByDefault([services](
                         DataServicesContext&&,
                         bool) -> Awaitable<std::optional<DataServices>> {
        co_return std::optional{DataServices::FromUnownedServices(services)};
      });
  ON_CALL(services_.session_service, GetUserId())
      .WillByDefault(Return(scada::NodeId{1, 100}));
  ON_CALL(method_service, Call(_, _, _, _)).WillByDefault([](auto&&...) {
    return scada::MakeMethodCallResult(scada::StatusCode::Bad_WrongNodeId);
  });
  StartApp();

  EXPECT_CALL(
      method_service,
      Call(_, scada::NodeId{scada::security::id::UserType_SaveProfile}, _, _))
      .Times(1)
      .WillOnce([](auto&&...) {
        return scada::MakeMethodCallResult(scada::StatusCode::Bad_WrongNodeId);
      });
  EXPECT_CALL(session_end_dialog_, RunMessageBox(_, _, _)).Times(0);

  Wait(app_.Quit());
}

// Backlog 1044: quitting is the operator's own request, so the local event it
// raises must not be critical -- a critical local event is what sounds the
// alarm tone, and the Client would beep once on every ordinary close.
TEST_F(ClientApplicationTest, QuitReportsDisconnectAsInformational) {
  StartApp();

  Wait(app_.Quit());

  const LocalEvents::Events& events = app_.local_events().events();
  auto disconnecting =
      std::ranges::find_if(events, [](const scada::Event* event) {
        return event->message.text == u"Disconnecting from server...";
      });
  ASSERT_NE(disconnecting, events.end());
  EXPECT_EQ((*disconnecting)->severity, scada::kSeverityNormal);
  EXPECT_TRUE(std::ranges::none_of(events, [](const scada::Event* event) {
    return event->severity >= scada::kSeverityCritical;
  }));
}

// Backlog 957: the local profile file is one per OS user, not per account, so
// on a shared workstation it holds whoever signed in last. These tests leave
// such a file behind and sign in under each kind of session.
class ClientApplicationLocalProfileTest : public ClientApplicationTest {
 protected:
  static constexpr int kWindowId = 1;
  static QRect WindowBounds() { return QRect{10, 20, 800, 600}; }
  static constexpr std::u16string_view kPreviousPageTitle =
      u"Previous operator's page";

  ClientApplicationLocalProfileTest() {
    Profile local;
    Page page;
    page.title = kPreviousPageTitle;
    local.AddPage(page);
    local.event_play_sound = false;
    MainWindowDef& window = local.GetMainWindow(kWindowId);
    window.bounds = WindowBounds();
    local.Save();

    services_with_methods_.method_service = &method_service_;
    ON_CALL(login_handler_, Call(_, _))
        .WillByDefault([this](DataServicesContext&&,
                              bool) -> Awaitable<std::optional<DataServices>> {
          co_return std::optional{
              DataServices::FromUnownedServices(services_with_methods_)};
        });
    ON_CALL(
        method_service_,
        Call(_, scada::NodeId{scada::security::id::UserType_SaveProfile}, _, _))
        .WillByDefault([](auto&&...) {
          return scada::MakeMethodCallResult(scada::StatusCode::Good);
        });
  }

  // Quits here rather than in the base destructor, which runs after
  // `method_service_` is gone.
  ~ClientApplicationLocalProfileTest() override { Wait(app_.Quit()); }

  void SignInAs(scada::NodeId user_id) {
    ON_CALL(services_.session_service, GetUserId())
        .WillByDefault(Return(std::move(user_id)));
  }

  // The answer a current server gives for an account that has never saved.
  void ServerAnswersEmptyProfile() {
    ON_CALL(
        method_service_,
        Call(_, scada::NodeId{scada::security::id::UserType_GetProfile}, _, _))
        .WillByDefault([](auto&&...) {
          return scada::MakeMethodCallResult(
              std::vector<scada::Variant>{scada::String{}, scada::UInt64{0}});
        });
  }

  bool HasPreviousOperatorsPage() {
    return std::ranges::any_of(
        app_.profile().pages | std::views::values,
        [](const Page& page) { return page.title == kPreviousPageTitle; });
  }

  NiceMock<scada::MockMethodService> method_service_;
  scada::services services_with_methods_ = services_.services();
};

TEST_F(ClientApplicationLocalProfileTest,
       NewAccountStartsFromDefaultProfileNotTheLocalFile) {
  SignInAs(scada::NodeId{1, 100});
  ServerAnswersEmptyProfile();

  StartApp();

  EXPECT_FALSE(HasPreviousOperatorsPage());
  EXPECT_TRUE(app_.profile().event_play_sound);
  // The machine's window placement is the one thing that carries over.
  const MainWindowDef* window = app_.profile().FindMainWindow(kWindowId);
  ASSERT_NE(window, nullptr);
  EXPECT_EQ(window->bounds, WindowBounds());
}

// Backlog 1014: a 2.5.7 Server cannot hold a profile. `MockMethodService`
// answers Bad_NotSupported and the legacy property read answers nothing, so the
// local file is all there is -- but the shared one holds the previous
// operator's settings, so a named account gets a file of its own and starts,
// the first time, from the default with only the window placement carried.
TEST_F(ClientApplicationLocalProfileTest,
       ServerThatCannotAnswerGivesTheAccountItsOwnLocalFile) {
  SignInAs(scada::NodeId{1, 100});

  StartApp();

  EXPECT_FALSE(HasPreviousOperatorsPage());
  EXPECT_TRUE(app_.profile().event_play_sound);
  const MainWindowDef* window = app_.profile().FindMainWindow(kWindowId);
  ASSERT_NE(window, nullptr);
  EXPECT_EQ(window->bounds, WindowBounds());
}

namespace {

// Writes a local profile file keyed by `account`, holding one page titled
// `page_title` and the alarm tone switched off.
void SaveAccountProfile(const scada::NodeId& account,
                        std::u16string_view page_title) {
  Profile profile;
  profile.SetAccountKey(account.ToString());
  Page page;
  page.title = page_title;
  profile.AddPage(page);
  profile.event_play_sound = false;
  profile.Save();
}

bool HasPage(const Profile& profile, std::u16string_view title) {
  return std::ranges::any_of(
      profile.pages | std::views::values,
      [title](const Page& page) { return page.title == title; });
}

}  // namespace

// The account's own file is what it gets back on the next sign-in, choices
// and all.
TEST_F(ClientApplicationLocalProfileTest,
       ServerThatCannotAnswerLoadsTheAccountsOwnLocalFile) {
  SaveAccountProfile(scada::NodeId{1, 100}, u"Own page");
  SignInAs(scada::NodeId{1, 100});

  StartApp();

  EXPECT_TRUE(HasPage(app_.profile(), u"Own page"));
  EXPECT_FALSE(app_.profile().event_play_sound);
  EXPECT_FALSE(HasPreviousOperatorsPage());
}

// Another operator's file stays theirs: a second account signing in on the
// same OS user does not pick it up.
TEST_F(ClientApplicationLocalProfileTest,
       ServerThatCannotAnswerDoesNotLoadAnotherAccountsFile) {
  SaveAccountProfile(scada::NodeId{1, 100}, u"Other operator's page");
  SignInAs(scada::NodeId{1, 101});

  StartApp();

  EXPECT_FALSE(HasPage(app_.profile(), u"Other operator's page"));
  EXPECT_TRUE(app_.profile().event_play_sound);
}

TEST_F(ClientApplicationLocalProfileTest, AnonymousSessionKeepsTheLocalFile) {
  ServerAnswersEmptyProfile();

  StartApp();

  EXPECT_TRUE(HasPreviousOperatorsPage());
  EXPECT_FALSE(app_.profile().event_play_sound);
}

// Backlog 887: «Отключиться от сервера» is how one operator hands the
// workstation to the next. The sign-out used to log the next operator in
// without reloading anything, so they kept the outgoing operator's pages and
// settings and the next save wrote them into the new account.
class ClientApplicationSignOutTest : public ClientApplicationLocalProfileTest {
 protected:
  static constexpr std::u16string_view kOutgoingPageTitle =
      u"Outgoing operator's page";
  const scada::NodeId kOutgoing{1, 100};
  const scada::NodeId kIncoming{1, 200};

  ClientApplicationSignOutTest() {
    // The outgoing account has a saved profile; the incoming one has none.
    ON_CALL(
        method_service_,
        Call(_, scada::NodeId{scada::security::id::UserType_GetProfile}, _, _))
        .WillByDefault([this](scada::NodeId user_id, auto&&...) {
          ++profile_reads_;
          std::string json;
          if (user_id == kOutgoing) {
            Profile outgoing;
            Page page;
            page.title = kOutgoingPageTitle;
            outgoing.AddPage(page);
            outgoing.event_play_sound = false;
            json = boost::json::serialize(profile_envelope::Wrap(
                outgoing.SaveToValue(), boost::json::value{}));
          }
          return scada::MakeMethodCallResult(std::vector<scada::Variant>{
              scada::String{std::move(json)}, scada::UInt64{1}});
        });
    ON_CALL(
        method_service_,
        Call(_, scada::NodeId{scada::security::id::UserType_SaveProfile}, _, _))
        .WillByDefault([this](scada::NodeId user_id, scada::NodeId,
                              std::vector<scada::Variant> arguments,
                              scada::ServiceContext) {
          const scada::String* json =
              arguments.empty() ? nullptr
                                : arguments[0].get_if<scada::String>();
          saves_.push_back({user_id, json && json->find("Outgoing operator") !=
                                                 std::string::npos});
          return scada::MakeMethodCallResult(scada::StatusCode::Good);
        });
    SignInAs(kOutgoing);
  }

  // Quits here for the same reason `ClientApplicationLocalProfileTest` does,
  // one level down: the quit saves the profile through the actions above,
  // which write `saves_` and `profile_reads_`, and the base destructors run
  // after those are gone. A test that never quits itself otherwise appends to
  // a freed vector: GCC 14's ASan reports it, and the Ubuntu CI leg segfaulted
  // on it (v2.6.0), while macOS and Windows passed.
  ~ClientApplicationSignOutTest() override { Wait(app_.Quit()); }

  bool HasOutgoingPage() {
    return std::ranges::any_of(
        app_.profile().pages | std::views::values,
        [](const Page& page) { return page.title == kOutgoingPageTitle; });
  }

  // The next login dialog signs the incoming operator in.
  void NextLoginIsTheIncomingOperator() {
    EXPECT_CALL(login_handler_, Call(_, /*allow_auto_login=*/false))
        .WillOnce([this](DataServicesContext&&,
                         bool) -> Awaitable<std::optional<DataServices>> {
          SignInAs(kIncoming);
          co_return std::optional{
              DataServices::FromUnownedServices(services_with_methods_)};
        });
  }

  // Runs a global command as the main menu would. Never touch the window
  // afterwards: a rebuild replaces it.
  void ExecuteGlobalCommand(unsigned command_id) {
    MainWindow& main_window = app_.main_window_manager().main_windows().front();
    NiceMock<MockDialogService> dialog_service;
    ASSERT_TRUE(app_.ExecuteGlobalCommandForTesting(
        command_id, GlobalCommandContext{.main_window = main_window,
                                         .dialog_service = dialog_service}));
  }

  // The rebuild is done once the profile has been read again and the main
  // window module has registered its commands anew.
  // The budget is generous because a rebuild stands the whole session up
  // again, which takes seconds on a machine other builds are loading; it ends
  // as soon as the rebuild does.
  bool WaitForRebuild() {
    return WaitUntil(
        [this] {
          return profile_reads_ == 2 &&
                 app_.HasGlobalCommandForTesting(ID_LOGOFF);
        },
        /*timeout_ms=*/60000);
  }

  struct Save {
    scada::NodeId user_id;
    bool carries_outgoing_page = false;
  };
  std::vector<Save> saves_;
  int profile_reads_ = 0;
};

TEST_F(ClientApplicationSignOutTest, NextOperatorGetsTheirOwnProfile) {
  StartApp();
  ASSERT_TRUE(HasOutgoingPage());
  ASSERT_FALSE(app_.profile().event_play_sound);

  NextLoginIsTheIncomingOperator();
  ExecuteGlobalCommand(ID_LOGOFF);
  ASSERT_TRUE(WaitForRebuild());

  EXPECT_FALSE(HasOutgoingPage());
  EXPECT_TRUE(app_.profile().event_play_sound);
  EXPECT_THAT(app_.main_window_manager().main_windows(), SizeIs(1));

  Wait(app_.Quit());
  // The outgoing operator's profile went to their own account at sign-out,
  // and the incoming one's save carries nothing of it.
  ASSERT_THAT(saves_, SizeIs(2));
  EXPECT_EQ(saves_[0].user_id, kOutgoing);
  EXPECT_TRUE(saves_[0].carries_outgoing_page);
  EXPECT_EQ(saves_[1].user_id, kIncoming);
  EXPECT_FALSE(saves_[1].carries_outgoing_page);
}

// Backlog 1072: the Client's own messages are the workstation's, not the
// account's. A sign-out used to destroy them with the event module, so the
// next operator never saw e.g. that a device may still be selected.
TEST_F(ClientApplicationSignOutTest,
       UnacknowledgedClientMessagesReachTheNextOperator) {
  StartApp();

  constexpr std::u16string_view kLeftOver = u"Device may stay selected";
  constexpr std::u16string_view kSeen = u"Already acknowledged";
  app_.local_events().ReportEvent(LocalEvents::SEV_ERROR, kLeftOver);
  app_.local_events().ReportEvent(LocalEvents::SEV_WARNING, kSeen);
  app_.local_events().AcknowledgeEvent(
      app_.local_events().events().back()->event_id);

  NextLoginIsTheIncomingOperator();
  ExecuteGlobalCommand(ID_LOGOFF);
  ASSERT_TRUE(WaitForRebuild());

  auto has_message = [this](std::u16string_view text) {
    return std::ranges::any_of(app_.local_events().events(),
                               [text](const scada::Event* event) {
                                 return event->message.text == text;
                               });
  };
  // Still waiting for an acknowledgement, under a different account...
  EXPECT_TRUE(has_message(kLeftOver));
  EXPECT_FALSE(has_message(kSeen));
  // ...and still counted as an alarm by the rebuilt session.
  const std::vector<events::AlarmSummary> alarms =
      events::CollectAlarms(app_.node_event_provider(), app_.local_events());
  EXPECT_THAT(alarms, SizeIs(1));
}

TEST_F(ClientApplicationSignOutTest,
       ConnectAfterACancelledSignOutGetsTheNextOperatorsProfile) {
  StartApp();

  // The sign-out's own dialog is closed...
  bool cancelled = false;
  EXPECT_CALL(login_handler_, Call(_, /*allow_auto_login=*/false))
      .WillOnce([&cancelled](DataServicesContext&&, bool) {
        cancelled = true;
        return MakeCanceledLogin();
      });
  ExecuteGlobalCommand(ID_LOGOFF);
  ASSERT_TRUE(WaitUntil([&] { return cancelled; }, /*timeout_ms=*/60000));
  Mock::VerifyAndClearExpectations(&login_handler_);

  // ...and «Подключиться к серверу...» signs the next operator in.
  NextLoginIsTheIncomingOperator();
  ExecuteGlobalCommand(ID_LOGIN);
  ASSERT_TRUE(WaitForRebuild());

  EXPECT_FALSE(HasOutgoingPage());
}

// Favourites with the whole client around them: the command, its dialog, the
// pane and the profile that the server keeps.
class ClientApplicationFavouritesTest
    : public ClientApplicationLocalProfileTest {
 protected:
  ClientApplicationFavouritesTest() {
    Profile profile;
    Page page;
    page.AddWindow(WindowDefinition{"Table"});
    profile.AddPage(page);
    stored_profile_ = boost::json::serialize(
        profile_envelope::Wrap(profile.SaveToValue(), boost::json::value{}));

    ON_CALL(
        method_service_,
        Call(_, scada::NodeId{scada::security::id::UserType_GetProfile}, _, _))
        .WillByDefault([this](auto&&...) {
          ++profile_reads_;
          return scada::MakeMethodCallResult(std::vector<scada::Variant>{
              scada::String{stored_profile_}, scada::UInt64{1}});
        });
    ON_CALL(
        method_service_,
        Call(_, scada::NodeId{scada::security::id::UserType_SaveProfile}, _, _))
        .WillByDefault([this](scada::NodeId, scada::NodeId,
                              std::vector<scada::Variant> arguments,
                              scada::ServiceContext) {
          stored_profile_ = arguments.at(0).get<scada::String>();
          return scada::MakeMethodCallResult(scada::StatusCode::Good);
        });
    SignInAs(scada::NodeId{1, 100});
  }

  // Quits here, while the actions above still have what they write.
  ~ClientApplicationFavouritesTest() override { Wait(app_.Quit()); }

  MainWindow& main_window() {
    return app_.main_window_manager().main_windows().front();
  }

  void ExecuteGlobalCommand(unsigned command_id) {
    ASSERT_TRUE(app_.ExecuteGlobalCommandForTesting(
        command_id, GlobalCommandContext{.main_window = main_window(),
                                         .dialog_service = dialog_service_}));
  }

  OpenedView* FindView(std::string_view type) {
    for (OpenedView* view : main_window().opened_views()) {
      if (view->window_info().name == type)
        return view;
    }
    return nullptr;
  }

  // Opens the Favorites pane and returns the titles under its first folder.
  std::vector<std::string> TitlesInFavoritesPane() {
    for (const WindowInfo& window_info :
         app_.controller_registry().window_infos()) {
      if (window_info.command_id == ID_FAVOURITES_VIEW)
        main_window().OpenPaneSync(window_info, /*activate=*/true);
    }
    OpenedView* pane = FindView("Favorites");
    EXPECT_NE(pane, nullptr);
    if (!pane)
      return {};
    const auto* tree = qobject_cast<QTreeView*>(pane->view());
    EXPECT_NE(tree, nullptr);
    if (!tree)
      return {};
    const QAbstractItemModel& model = *tree->model();
    const QModelIndex folder = model.index(0, 0, tree->rootIndex());
    std::vector<std::string> titles;
    for (int row = 0; row < model.rowCount(folder); ++row)
      titles.push_back(
          model.index(row, 0, folder).data().toString().toStdString());
    return titles;
  }

  DialogServiceImplQt dialog_service_;
  std::string stored_profile_;
  int profile_reads_ = 0;
};

// Backlog 319: the command once opened no dialog, and only a unit test with a
// window of its own would have told.
TEST_F(ClientApplicationFavouritesTest, AnAddedWindowIsThereAfterTheNextLogin) {
  StartApp();
  OpenedView* table = FindView("Table");
  ASSERT_NE(table, nullptr);
  main_window().ActivateView(*table);

  ExecuteGlobalCommand(ID_VIEW_ADD_TO_FAVOURITES);
  QDialog* dialog = nullptr;
  ASSERT_TRUE(WaitUntil([&] {
    for (QWidget* widget : QApplication::topLevelWidgets()) {
      if (auto* visible = qobject_cast<QDialog*>(widget);
          visible && visible->isVisible()) {
        dialog = visible;
      }
    }
    return dialog != nullptr;
  }));
  auto* name = dialog->findChild<QLineEdit*>("nameLineEdit");
  ASSERT_NE(name, nullptr);
  name->setText("Feeder 7");
  dialog->accept();

  EXPECT_THAT(TitlesInFavoritesPane(), ElementsAre("Feeder 7"));

  // Signs out and in again as the same operator.
  ExecuteGlobalCommand(ID_LOGOFF);
  ASSERT_TRUE(WaitUntil(
      [this] {
        return profile_reads_ == 2 &&
               app_.HasGlobalCommandForTesting(ID_LOGOFF);
      },
      /*timeout_ms=*/60000));

  EXPECT_THAT(TitlesInFavoritesPane(), ElementsAre("Feeder 7"));
}

// Ensure that the initial page is created and all windows are defined.
TEST_F(ClientApplicationTest, RunWithNewProfile) {
  StartApp();
}

// Backlog 1098: a signed-in session carries "Change Password..." for its own
// account as a global command -- reachable from the Settings menu and the
// palette with nothing selected -- rather than only the Configure-gated
// "Set Password..." on a selected user node.
TEST_F(ClientApplicationTest, SignedInSessionCanChangeItsOwnPassword) {
  StartApp();
  EXPECT_TRUE(app_.HasGlobalCommandForTesting(ID_CHANGE_OWN_PASSWORD));
}

// Ensure that the initial page is created and all windows are defined.
TEST_F(ClientApplicationTest, OpensKnownWindows) {
  {
    Profile profile;
    profile.AddPage(MakeKnownWindowsPage());
    profile.Save();
  }

  StartApp();

  const auto& main_windows = app_.main_window_manager().main_windows();
  ASSERT_THAT(main_windows, SizeIs(1));
  const MainWindow& main_window = main_windows.front();
  std::vector<std::string_view> opened_view_types;
  for (const OpenedView* opened_view : main_window.opened_views()) {
    opened_view_types.emplace_back(opened_view->window_info().name);
  }
  // Not every known type stays open: the activity rail owns the sidebar, and
  // conforming the page to its active pane mode closes the panes outside that
  // mode and opens the ones inside it. A page naming every type resolves to the
  // Objects mode (Struct + Portfolio), so the other modes' panes — Subsystems,
  // FileSystemView, Favorites, Nodes — are closed again, and Portfolio joins
  // even though the page never listed it. Everything that is not a sidebar pane
  // opens, which is what this test is for: each registered window type builds a
  // view without throwing.
  std::vector<std::string_view> expected;
  for (std::string_view type : kKnownWindowTypes) {
    if (type != "Subsystems" && type != "FileSystemView" &&
        type != "Favorites" && type != "Nodes") {
      expected.push_back(type);
    }
  }
  expected.push_back("Portfolio");

  EXPECT_THAT(opened_view_types, UnorderedElementsAreArray(expected));
}

// Ensures that Modus displays show the actual server data when the application
// starts.
TEST_F(ClientApplicationTestBase, DisplaysActualDataOnStart) {
  auto node_id = scada::NodeId{1, 1};
  auto initial_timestamp = scada::Now();
  auto initial_data_value =
      scada::DataValue{"initial-value", /*qualifier=*/{},
                       /*source_timestamp=*/initial_timestamp,
                       /*server_timestamp=*/initial_timestamp};

  ClientApplication app{
      ClientApplicationContext{.executor_ = executor_,
                               .login_handler_ = login_handler_.AsStdFunction(),
                               .timed_data_service_override_ =
                                   std::make_unique<FixedValueTimedDataService>(
                                       node_id, initial_data_value),
                               .node_service_override_ = node_service_override_,
                               .module_configurator_ = MakeUnitTestModules()}};

  EXPECT_TRUE(Wait(app.Start()));

  TimedDataSpec timed_data;
  timed_data.Connect(app.timed_data_service(), node_id);
  ASSERT_TRUE(
      WaitUntil([&] { return timed_data.current() == initial_data_value; }));
  EXPECT_EQ(timed_data.current(), initial_data_value);

  Wait(app.Quit());
}

// Constructs its own `ClientApplication` so individual tests can inject a
// custom `module_configurator_` to observe `BuildModuleContext()`.
class ClientApplicationConfiguratorTest : public Test {
 public:
  ClientApplicationConfiguratorTest() {
    MainWindow::SetHideForTesting();
    EventDispatcher::SetSilentForTesting();
    Speech::SetSilentForTesting();
    ON_CALL(login_handler_,
            Call(/*services_context=*/_, /*allow_auto_login=*/_))
        .WillByDefault([this](DataServicesContext&&,
                              bool) -> Awaitable<std::optional<DataServices>> {
          co_return std::optional{
              DataServices::FromUnownedServices(services_.services())};
        });
  }

 protected:
  template <class T>
  T Wait(Awaitable<T> pending) {
    return WaitForClientApplicationAwaitable(
        io_context_,
        StartClientApplicationAwaitable(executor_, std::move(pending)));
  }

  void Wait(Awaitable<void> pending) {
    WaitForClientApplicationAwaitable(
        io_context_,
        StartClientApplicationAwaitable(executor_, std::move(pending)));
  }

  boost::asio::io_context io_context_;
  AppEnvironment app_env_;
  AnyExecutor executor_ = MakeAnyExecutor(std::make_shared<MessageLoopQt>());
  scada_test::ScadaTestAddressSpace address_space_;
  std::shared_ptr<NodeService> node_service_override_ =
      MakeClientTestNodeService(address_space_);
  scada::MockServices services_;
  scada::base::ScopedPathOverride private_dir_override_{client::DIR_PRIVATE};
  NiceMock<MockFunction<Awaitable<std::optional<DataServices>>(
      DataServicesContext&& services_context,
      bool allow_auto_login)>>
      login_handler_;
};

// PostLogin's RunModuleConfigurator phase invokes module_configurator_ with
// the context returned by BuildModuleContext(). Verify the configurator is
// called, and that the references it receives point at the application's
// own modules.
TEST_F(ClientApplicationConfiguratorTest,
       InvokesConfiguratorWithPopulatedContext) {
  bool called = false;
  Profile* captured_profile = nullptr;
  NodeService* captured_node_service = nullptr;
  TaskManager* captured_task_manager = nullptr;
  TimedDataService* captured_timed_data = nullptr;
  ControllerRegistry* captured_controller_registry = nullptr;
  AnyExecutor captured_executor;

  auto capturing_configurator =
      [&, default_configurator =
              MakeUnitTestModules()](ClientApplicationModuleContext& ctx) {
        called = true;
        captured_profile = &ctx.profile_;
        captured_node_service = &ctx.node_service_;
        captured_task_manager = &ctx.task_manager_;
        captured_timed_data = &ctx.timed_data_service_;
        captured_controller_registry = &ctx.controller_registry_;
        captured_executor = ctx.executor_;
        default_configurator(ctx);
      };

  ClientApplication app{ClientApplicationContext{
      .executor_ = executor_,
      .login_handler_ = login_handler_.AsStdFunction(),
      .node_service_override_ = node_service_override_,
      .module_configurator_ = std::move(capturing_configurator),
  }};

  EXPECT_TRUE(Wait(app.Start()));

  EXPECT_TRUE(called);
  EXPECT_EQ(captured_profile, &app.profile());
  EXPECT_EQ(captured_timed_data, &app.timed_data_service());
  EXPECT_EQ(captured_controller_registry, &app.controller_registry());
  EXPECT_EQ(captured_executor, executor_);
  EXPECT_NE(captured_node_service, nullptr);
  EXPECT_NE(captured_task_manager, nullptr);

  Wait(app.Quit());
}
