#include "app/app_init.h"
#include "app/client_application.h"
#include "app/qt/e2e_test_support.h"
#include "app/qt/installed_appearance.h"
#include "app/qt/installed_style.h"
#include "app/qt/installed_translation.h"
#include "app/qt/startup_flow.h"
#include "app/startup_exception.h"
#include "aui/qt/message_loop_qt.h"
#include "aui/translation.h"
#include "base/any_executor.h"
#include "base/any_executor_timer.h"
#include "base/boost_log.h"
#include "base/e2e_test_hooks.h"
#include "base/program_options.h"
#include "services/core_ui_text.h"
#ifdef _WIN32
#include "base/win/gdiplus_initializer.h"
#endif
#include "modules/login/login_dialog.h"
#include "modules/login/login_settings.h"
#include "services/atl_module.h"
#include "services/connection_manager.h"

#ifdef _WIN32
#include <Windows.h>
#endif
#include <QApplication>
#include <QIcon>
#include <QSettings>
#include <QString>
#include <QTimer>
#include <cstdlib>
#include <exception>
#include <memory>
#include <string>
#include <utility>

using namespace std::chrono_literals;

DummyAtlModule _Module;

namespace {

void LogQtEventException(std::exception_ptr exception) {
  try {
    std::rethrow_exception(exception);
  } catch (const std::exception& e) {
    BOOST_LOG_TRIVIAL(error) << "Unhandled exception in Qt event handler"
                             << " | Error = " << e.what();
    client::ReportE2eStatusIfUnset("failure: qt-event");
  } catch (...) {
    BOOST_LOG_TRIVIAL(error)
        << "Unhandled unknown exception in Qt event handler";
    client::ReportE2eStatusIfUnset("failure: qt-event");
  }
}

[[noreturn]] void OnTerminate() {
  auto exception = std::current_exception();
  if (exception) {
    LogQtEventException(exception);
  } else {
    BOOST_LOG_TRIVIAL(error)
        << "std::terminate called without an active exception";
    client::ReportE2eStatusIfUnset("failure: terminate");
  }
  std::_Exit(1);
}

class SafeApplication final : public QApplication {
 public:
  using QApplication::QApplication;

  bool notify(QObject* receiver, QEvent* event) override {
    try {
      return QApplication::notify(receiver, event);
    } catch (...) {
      LogQtEventException(std::current_exception());
      return false;
    }
  }
};

void ShowStartupTrace(const wchar_t* message) {
#ifdef _WIN32
  OutputDebugStringW(message);
  OutputDebugStringW(L"\n");
  MessageBoxW(nullptr, message, L"SCADA Client Startup", MB_OK | MB_ICONERROR);
#else
  std::wstring wide_message{message};
  BOOST_LOG_TRIVIAL(error) << "SCADA Client Startup: "
                           << std::string{wide_message.begin(),
                                          wide_message.end()};
#endif
}

void LogStartupException(std::exception_ptr exception) {
  if (auto description = DescribeStartupException(exception)) {
    BOOST_LOG_TRIVIAL(error) << "Client startup failed: " << *description;
  }
}

// Redirects QSettings into `--test-data-dir` when the E2E harness supplied one.
//
// The default QSettings location is per-user and therefore shared by every
// client on the machine: the registry under HKCU\Software\Telecontrol on
// Windows, a preferences plist on macOS. Two E2E runs from two checkouts open
// the same one, and so does the developer's own client. It is the same hazard
// `--test-data-dir` already closes for profile.json and the file cache
// (client_paths.cpp) — the store here holds `Style` and `Ux/Theme`, so
// whichever colour scheme somebody last picked interactively decides what an
// offscreen E2E client renders.
//
// An INI file inside the run's own workspace makes the store per-run,
// disposable with the workspace, and readable next to the logs when a run is
// preserved.
void InitE2eSettingsOverride() {
  const std::string test_data_dir = client::GetOptionValue("test-data-dir");
  if (test_data_dir.empty())
    return;

  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                     QString::fromStdString(test_data_dir));
}

}  // namespace

int main(int argc, char* argv[]) {
  try {
    AppInit app_init{argc, argv};
    std::set_terminate(&OnTerminate);

#ifdef _WIN32
    GdiplusInitializer gdiplus;
#endif

    SafeApplication qapp(argc, argv);

    // Register the compiled-in Qt resources (res/client.qrc). Without this the
    // optimized app executable dead-strips the auto-init for
    // qInitResources_client, leaving every ":/..." resource (window icon, tree
    // node icons, toolbar icons) unregistered at runtime on macOS.
    Q_INIT_RESOURCE(client);

    QApplication::setApplicationName("Telecontrol SCADA Client");
    QApplication::setOrganizationName("Telecontrol");
    QApplication::setOrganizationDomain("telecontrol.ru");
    QApplication::setApplicationVersion(QStringLiteral(SCADA_CLIENT_VERSION));
    QApplication::setApplicationDisplayName(
        QObject::tr("Telecontrol SCADA Client"));
    QApplication::setWindowIcon(QIcon{":/client.ico"});
    QApplication::setQuitOnLastWindowClosed(false);

    InitE2eSettingsOverride();

    // The `--locale` switch reaches the translation layer here, before the
    // catalogs are chosen: `UiLocaleName()` is what both InstalledTranslation
    // and the session's LocaleIds resolve through, and aui cannot read the
    // command line itself (see aui/translation.h).
    SetUiLocaleOverride(client::GetOptionValue("locale"));
    // The stored choice outranks the switch, so on a machine where a language
    // has ever been picked `--locale` changes nothing. Say so once rather than
    // let it look like a client that ignores its language (backlog 809).
    if (const std::string shadowed_by = UiLocaleOverrideShadowedBy();
        !shadowed_by.empty()) {
      BOOST_LOG_TRIVIAL(warning)
          << "--locale=" << client::GetOptionValue("locale")
          << " has no effect: the language chosen in Settings (" << shadowed_by
          << ") takes precedence. Change it in Settings, or clear the stored "
             "LocaleName, to use the switch.";
    }

    QSettings settings;
    InstalledTranslation installed_translation{settings};
    // After the language is settled, like the catalogs it decides.
    InstallDisplayNumberFormat();
    InstalledStyle installed_style{settings};

    // Experimental UX design-token theming, restored from the operator's
    // Settings → Colour scheme choice and persisted again on exit. Opt-in and
    // off by default; see installed_appearance.h for the settings it reads and
    // docs/client/ux/ plus client/CLAUDE.md ("UX design system") for the why.
    InstalledAppearance installed_appearance{settings};

    // `QApplication` must be created.
    auto executor = MakeAnyExecutor(std::make_shared<MessageLoopQt>());

    // There is deliberately no `io_context` here. The client's sockets and
    // timers are built on `executor`, and asio services them on a thread it
    // spawns itself for the executor's `execution_context`; a local io_context
    // would have nothing registered on it. See docs/client/message-loop.md §1.
    ClientApplication app{ClientApplicationContext{
        .executor_ = executor,
        .login_handler_ =
            [executor](DataServicesContext&& services_context,
                       bool allow_auto_login) {
              return ExecuteLoginDialog(executor, std::move(services_context),
                                        /*settings_store=*/{},
                                        allow_auto_login);
            },
        // The Connections list beside the login's settings, read after each
        // sign-in (docs/product/qt-client-multi-server.md).
        .read_connections_ =
            [] {
              return ReadConnectionDefinitions(*CreateUserSettingsStore());
            },
        .write_connections_ =
            [](const std::vector<ConnectionDefinition>& definitions) {
              WriteConnectionDefinitions(*CreateUserSettingsStore(),
                                         definitions);
            },
        .connection_security_ =
            [](const ConnectionDefinition& definition) {
              return MakeClientSecuritySettings(definition.security_mode);
            }}};

    auto startup_flow_context = client::QtStartupFlowContext{
        .executor = executor,
        .start = [&app] { return app.Start(); },
        .run_object_view_values_check =
            [&app, executor] {
              return client::RunE2eObjectViewValuesCheck(app, executor);
            },
        .run_operator_use_case_smoke =
            [&app] { return client::RunE2eOperatorUseCaseSmoke(app); },
        .run_object_tree_labels_check =
            [&app, executor] {
              return client::RunE2eObjectTreeLabelsCheck(app, executor);
            },
        .run_hardware_tree_devices_check =
            [&app, executor] {
              return client::RunE2eHardwareTreeDevicesCheck(app, executor);
            },
        .run_historical_timed_data_check =
            [&app, executor] {
              return client::RunE2eHistoricalTimedDataCheck(app, executor);
            },
        .run_profile_save_check =
            [&app] { return client::RunE2eProfileSaveCheck(app); },
        .run_display_menu_check =
            [&app, executor] {
              return client::RunE2eDisplayMenuCheck(app, executor);
            },
        .run_alarms_check =
            [&app, executor] {
              return client::RunE2eAlarmsCheck(app, executor);
            },
        .run_application = [&app] { return app.Run(); },
        .log_startup_exception = &LogStartupException,
        .report_startup_success_if_unset =
            [] { client::ReportE2eStatusIfUnset("success"); },
        .report_startup_failure_if_unset =
            [] { client::ReportE2eStatusIfUnset("failure: startup"); },
        .on_e2e_run_completed =
            [] {
              BOOST_LOG_TRIVIAL(info)
                  << "E2E mode: application run loop completed";
            },
        .quit_application = &QApplication::quit,
        .e2e_test_mode = client::IsE2eTestMode(),
    };
    CoSpawn(executor, [context = std::move(startup_flow_context)]() mutable {
      return client::RunQtStartupFlow(std::move(context));
    });

    return QApplication::exec();
  } catch (const std::exception&) {
    auto exception = std::current_exception();
    if (auto message = GetStartupErrorMessage(exception)) {
      std::wstring wide_message{message->begin(), message->end()};
      ShowStartupTrace(wide_message.c_str());
      return -1;
    }
    return 0;
  } catch (...) {
    ShowStartupTrace(L"main() failed with an unknown exception");
    return -1;
  }
}
