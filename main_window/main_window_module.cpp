#include "main_window/main_window_module.h"

#include "aui/dialog_service.h"
#include "aui/prompt_dialog.h"
#include "aui/translation.h"
#include "base/boost_log.h"
#include "base/check.h"
#include "common/master_data_services.h"
#include "controller/action_manager.h"
#include "controller/command_registry.h"
#include "controller/command_ui_registry.h"
#include "controller/controller_context.h"
#include "controller/controller_registry.h"
#include "core/default_node_command_registry.h"
#include "core/global_command_context.h"
#include "events/event_fetcher.h"
#include "main_window/context_menu_model.h"
#include "main_window/event_dispatcher.h"
#include "main_window/main_menu/main_menu_model.h"
#include "main_window/main_window.h"
#include "main_window/main_window_command_router.h"
#include "main_window/main_window_interface.h"
#include "main_window/main_window_manager.h"
#include "main_window/main_window_module.h"
#include "main_window/main_window_util.h"
#include "main_window/opened_view/opened_view_command_registry.h"
#include "main_window/opened_view/opened_view_command_router.h"
#include "main_window/opened_view/opened_view_interface.h"
#include "main_window/pages/page_commands.h"
#include "main_window/selection_command_router.h"
#include "main_window/standard_command_ids.h"
#include "main_window/status_bar/status_bar_model_builder.h"
#include "main_window/window_definition_builder.h"
#include "modules/node_properties/node_property_component.h"
#include "modules/write/control_confirmation.h"
#include "node_service/node_ref.h"
#include "profile/profile.h"
#include "resources/common_resources.h"
#include "scada/co_result.h"
#include "scada/session_service.h"
#include "services/speech_service.h"
#include "services/task_manager.h"

#if defined(UI_QT)
#include "main_window/main_window_qt.h"
#include <QApplication>
#include <QSettings>
#endif

namespace {

#if defined(UI_QT)
std::unique_ptr<MainWindow> CreateMainWindow(MainWindowContext&& context) {
  return std::make_unique<MainWindow>(std::move(context));
}
#endif

Awaitable<void> ShowRenameWindowDialogAsync(DialogService& dialog_service,
                                            OpenedViewInterface* view,
                                            CancelationRef view_alive,
                                            std::u16string current_view_title) {
  auto title =
      co_await RunPromptDialog(dialog_service, Translate("Name:"),
                               Translate("Rename"), current_view_title);
  // The view can close itself under the prompt: the Properties window does
  // when its node is deleted.
  if (view_alive.canceled())
    co_return;
  view->SetWindowTitle(title);
  co_return;
}

void ShowRenameWindowDialog(AnyExecutor executor,
                            const GlobalCommandContext& context) {
  auto* view = context.main_window.GetActiveView();
  if (!view || view->GetWindowInfo().is_pane()) {
    return;
  }

  // Taken here, not in the coroutine: that starts on a later executor turn,
  // and the view can be gone by then.
  CoSpawn(executor, [&dialog_service = context.dialog_service, view,
                     view_alive = view->GetLifetimeRef(),
                     current_view_title = view->GetWindowTitle()] {
    return ShowRenameWindowDialogAsync(dialog_service, view, view_alive,
                                       current_view_title);
  });
}

BasicCommand<GlobalCommandContext> MakeMainWindowOptionCommand(
    unsigned command_id,
    std::u16string_view title,
    Profile& profile,
    bool MainWindowDef::* option) {
  return {
      .command_id = command_id,
      .title = std::u16string{title},
      .menu_group = MenuGroup::MAIN_WINDOW_SETTINGS,
      .execute_handler =
          [&profile, option](const GlobalCommandContext& context) {
            MainWindowDef& prefs =
                profile.GetMainWindow(context.main_window.GetMainWindowId());
            prefs.*option = !(prefs.*option);
            profile.NotifyChange();
          },
      .checked_handler =
          [&profile, option](const GlobalCommandContext& context) {
            const MainWindowDef* prefs =
                profile.FindMainWindow(context.main_window.GetMainWindowId());
            return prefs && prefs->*option;
          }};
}

BasicCommand<GlobalCommandContext> MakeProfileOptionCommand(
    unsigned command_id,
    std::u16string_view title,
    Profile& profile,
    bool Profile::* option,
    std::function<bool()> enabled_handler = {}) {
  return {.command_id = command_id,
          .title = std::u16string{title},
          .execute_handler =
              [&profile, option](const GlobalCommandContext&) {
                profile.*option = !(profile.*option);
              },
          .enabled_handler =
              [enabled_handler =
                   std::move(enabled_handler)](const GlobalCommandContext&) {
                return !enabled_handler || enabled_handler();
              },
          .checked_handler =
              [&profile, option](const GlobalCommandContext&) {
                return profile.*option;
              }};
}

#if defined(UI_QT)
QString GetSelectedLocaleName() {
  // One source of truth for "which language is this client in": the same
  // answer is sent to the server as the session's LocaleIds, so the menu's
  // radio state and the language node names arrive in cannot disagree.
  return QString::fromStdString(UiLocaleName());
}

bool IsRussianLocale(QStringView locale_name) {
  return locale_name.startsWith(u"ru", Qt::CaseInsensitive);
}

void SetLocaleName(std::string_view locale_name) {
  QSettings settings;
  settings.setValue("LocaleName",
                    QString::fromStdString(std::string(locale_name)));
}

void ApplyLanguageSelection(const AnyExecutor& executor,
                            const GlobalCommandContext& context,
                            std::string_view locale_name) {
  SetLocaleName(locale_name);
  CoSpawn(
      executor,
      [&dialog_service = context.dialog_service]() -> Awaitable<void> {
        auto result = co_await dialog_service.RunMessageBox(
            Translate("Restart the application to apply the new language now?"),
            Translate("Language"), MessageBoxMode::QuestionYesNo);
        if (result == MessageBoxResult::Yes) {
          QApplication::quit();
        }
        co_return;
      });
}

BasicCommand<GlobalCommandContext> MakeLanguageCommand(
    AnyExecutor executor,
    unsigned command_id,
    std::u16string_view title,
    std::string_view locale_name,
    bool is_russian) {
  return {.command_id = command_id,
          .title = std::u16string{title},
          .execute_handler =
              [executor = std::move(executor),
               locale_name](const GlobalCommandContext& context) {
                ApplyLanguageSelection(executor, context, locale_name);
              },
          .checked_handler =
              [is_russian](const GlobalCommandContext&) {
                return IsRussianLocale(GetSelectedLocaleName()) == is_russian;
              }};
}
#endif

void RegisterMainWindowCommandActions(
    AnyExecutor executor,
    Profile& profile,
    SpeechService& speech_service,
    scada::SessionService& session_service,
    MainWindowManager& main_window_manager,
    std::function<void()> login_handler,
    std::function<void()> sign_out_handler,
    BasicCommandRegistry<GlobalCommandContext>& global_commands,
    UiCommandRegistry& ui_command_registry) {
  global_commands.AddCommand(
      BasicCommand<GlobalCommandContext>{ID_WINDOW_NEW}
          .set_available_handler([](const GlobalCommandContext& context) {
            return context.main_window.GetActiveView() != nullptr;
          })
          .set_execute_handler(
              [&main_window_manager](const GlobalCommandContext&) {
                main_window_manager.CreateMainWindow();
              }));
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Window,
                                   .order = 100,
                                   .command_id = ID_WINDOW_NEW,
                                   .title = Translate("New")});

  global_commands.AddCommand(
      BasicCommand<GlobalCommandContext>{ID_VIEW_CHANGE_TITLE}
          .set_available_handler([](const GlobalCommandContext& context) {
            return context.main_window.GetActiveView() != nullptr;
          })
          .set_enabled_handler([](const GlobalCommandContext& context) {
            auto* active_view = context.main_window.GetActiveView();
            return active_view && !active_view->GetWindowInfo().is_pane();
          })
          .set_execute_handler(
              [executor = executor](const GlobalCommandContext& context) {
                ShowRenameWindowDialog(executor, context);
              }));
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Window,
                                   .order = 200,
                                   .command_id = ID_VIEW_CHANGE_TITLE,
                                   .title = Translate("Rename"),
                                   .separator_before = true});
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Window,
                                   .order = 220,
                                   .command_id = ID_VIEW_CLOSE,
                                   .title = Translate("Close")});

  global_commands.AddCommand(
      BasicCommand<GlobalCommandContext>{ID_LOGIN}
          .set_enabled_handler([&session_service](const GlobalCommandContext&) {
            return !session_service.IsConnected();
          })
          .set_execute_handler([login_handler](const GlobalCommandContext&) {
            login_handler();
          }));
  global_commands.AddCommand(
      BasicCommand<GlobalCommandContext>{ID_LOGOFF}
          .set_enabled_handler([&session_service](const GlobalCommandContext&) {
            return session_service.IsConnected();
          })
          .set_execute_handler([sign_out_handler](const GlobalCommandContext&) {
            sign_out_handler();
          }));
  // Shipped, not debug-only. These two were behind `#if !defined(NDEBUG)`
  // until 2026-09-20, which meant the only way out of a session in a release
  // build was to quit the application -- and with the login dialog's `Auto:`
  // box ticked, quitting and reopening signs the same operator straight back
  // in. The dialog either of them opens never auto-submits, so they are the
  // handover route even with that box ticked (backlog 934). Their handlers
  // pair: exactly one is enabled at a time.
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::More,
                                   .order = 900,
                                   .command_id = ID_LOGIN,
                                   .title = Translate("Connect to Server..."),
                                   .separator_before = true});
  ui_command_registry.AddMenuItem(
      {.menu_id = MainMenuId::More,
       .order = 910,
       .command_id = ID_LOGOFF,
       .title = Translate("Disconnect from Server")});

#if defined(UI_QT)
  global_commands.AddCommand(
      BasicCommand<GlobalCommandContext>{ID_WINDOW_SPLIT_HORZ}
          .set_available_handler([](const GlobalCommandContext& context) {
            return context.main_window.GetActiveView() != nullptr;
          })
          .set_execute_handler([](const GlobalCommandContext& context) {
            if (auto* active_view = context.main_window.GetActiveView()) {
              context.main_window.SplitView(*active_view,
                                            /*vertically=*/true);
            }
          }));
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Window,
                                   .order = 300,
                                   .command_id = ID_WINDOW_SPLIT_HORZ,
                                   .title = Translate("Split Horizontally"),
                                   .separator_before = true});
  global_commands.AddCommand(
      BasicCommand<GlobalCommandContext>{ID_WINDOW_SPLIT_VERT}
          .set_available_handler([](const GlobalCommandContext& context) {
            return context.main_window.GetActiveView() != nullptr;
          })
          .set_execute_handler([](const GlobalCommandContext& context) {
            if (auto* active_view = context.main_window.GetActiveView()) {
              context.main_window.SplitView(*active_view,
                                            /*vertically=*/false);
            }
          }));
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Window,
                                   .order = 310,
                                   .command_id = ID_WINDOW_SPLIT_VERT,
                                   .title = Translate("Split Vertically")});

  // Window > Inspector. Closing the Inspector is one click on its title bar,
  // and until this item the only way back was a double-click on an event or
  // the dock area's context menu, which nothing on screen points to. Ctrl+I
  // (Cmd+I on a Mac) is the web client's key for the same toggle.
  ui_command_registry.AddAction(
      Action{.command_id_ = ID_VIEW_INSPECTOR,
             .category_ = CATEGORY_VIEW,
             .title_ = Translate("Inspector"),
             .flags_ = Action::CHECKABLE,
             .shortcut_ =
                 Shortcut{scada::aui::ControlModifier, scada::aui::KeyCode::I}},
      CommandPlacements{.context_menu = false});
  global_commands.AddCommand(
      BasicCommand<GlobalCommandContext>{ID_VIEW_INSPECTOR}
          .set_available_handler([](const GlobalCommandContext& context) {
            return context.main_window.HasInspector();
          })
          .set_checked_handler([](const GlobalCommandContext& context) {
            return context.main_window.IsInspectorVisible();
          })
          .set_execute_handler([](const GlobalCommandContext& context) {
            context.main_window.SetInspectorVisible(
                !context.main_window.IsInspectorVisible());
          }));
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Window,
                                   .order = 320,
                                   .command_id = ID_VIEW_INSPECTOR,
                                   .title = Translate("Inspector"),
                                   .checkable = true,
                                   .separator_before = true});
#endif

  global_commands.AddCommand(
      MakeMainWindowOptionCommand(ID_VIEW_STATUS_BAR, Translate("Status Bar"),
                                  profile, &MainWindowDef::status_bar));

#if defined(UI_QT)
  global_commands.AddCommand(MakeLanguageCommand(executor, ID_LANGUAGE_ENGLISH,
                                                 Translate("English"), "en",
                                                 /*is_russian=*/false));
  global_commands.AddCommand(MakeLanguageCommand(executor, ID_LANGUAGE_RUSSIAN,
                                                 Translate("Russian"), "ru_RU",
                                                 /*is_russian=*/true));
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Language,
                                   .order = 100,
                                   .command_id = ID_LANGUAGE_ENGLISH,
                                   .checkable = true});
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Language,
                                   .order = 200,
                                   .command_id = ID_LANGUAGE_RUSSIAN,
                                   .checkable = true});
#else
  (void)executor;
#endif

  global_commands.AddCommand(MakeProfileOptionCommand(
      ID_SHOW_WRITEOK, Translate("Control Success Message"), profile,
      &Profile::show_write_ok));
  global_commands.AddCommand(MakeProfileOptionCommand(
      ID_SHOW_EVENTS, Translate("Show Events on Arrival"), profile,
      &Profile::event_auto_show));
  global_commands.AddCommand(MakeProfileOptionCommand(
      ID_HIDE_EVENTS, Translate("Hide Events on Acknowledge"), profile,
      &Profile::event_auto_hide));
  // Only an administrator may switch control confirmation off (backlog 1118).
  // For anyone else the toggle stays visible but disabled, ticked because
  // confirmation applies to them whatever the profile holds, and says why —
  // disable, don't hide (principle §7).
  global_commands.AddCommand(
      BasicCommand<GlobalCommandContext>{ID_WRITE_CONFIRMATION}
          .set_title(Translate("Control Confirmation"))
          .set_execute_handler(
              [&profile, &session_service](const GlobalCommandContext&) {
                if (CanSwitchOffControlConfirmation(session_service))
                  profile.control_confirmation = !profile.control_confirmation;
              })
          .set_enabled_handler([&session_service](const GlobalCommandContext&) {
            return CanSwitchOffControlConfirmation(session_service);
          })
          .set_checked_handler(
              [&profile, &session_service](const GlobalCommandContext&) {
                return IsControlConfirmationRequired(
                    profile.control_confirmation,
                    CanSwitchOffControlConfirmation(session_service));
              })
          .set_disabled_reason_handler([](const GlobalCommandContext&) {
            return Translate(ControlConfirmationAdminOnlyText());
          }));
  BasicCommand<GlobalCommandContext> inspector_always =
      MakeProfileOptionCommand(ID_OPT_INSPECTOR_ALWAYS,
                               Translate("Always Show the Inspector"), profile,
                               &Profile::inspector_always);
  // The open windows follow at once.
  inspector_always.execute_handler =
      [&profile, toggle = std::move(inspector_always.execute_handler)](
          const GlobalCommandContext& context) {
        toggle(context);
        profile.NotifyChange();
      };
  global_commands.AddCommand(std::move(inspector_always));
  global_commands.AddCommand(MakeProfileOptionCommand(
      ID_OPT_SPEECH, Translate("Speech"), profile, &Profile::speech_enabled,
      [&speech_service] { return speech_service.is_ok(); }));
  global_commands.AddCommand(MakeProfileOptionCommand(
      ID_EVENT_FLASH_WINDOW, Translate("Flash Main Window on Event"), profile,
      &Profile::event_flash_window));
  global_commands.AddCommand(MakeProfileOptionCommand(
      ID_EVENT_PLAY_SOUND, Translate("Sound Alarm on Event"), profile,
      &Profile::event_play_sound));

  // One command behind both entry points — the Settings menu item and the
  // activity rail's pinned Settings utility — so the two cannot drift. It also
  // puts the surface in the Ctrl-K palette, which every other shell command is
  // already reachable from.
  global_commands.AddCommand(
      {.command_id = ID_SETTINGS,
       .title = Translate("Settings..."),
       .execute_handler = [](const GlobalCommandContext& context) {
         context.main_window.ShowSettings();
       }});

  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Settings,
                                   .order = 100,
                                   .command_id = ID_OPT_INSPECTOR_ALWAYS,
                                   .checkable = true});
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Settings,
                                   .order = 200,
                                   .command_id = ID_WRITE_CONFIRMATION,
                                   .checkable = true,
                                   .separator_before = true});
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Settings,
                                   .order = 210,
                                   .command_id = ID_SHOW_WRITEOK,
                                   .checkable = true});
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Settings,
                                   .order = 300,
                                   .command_id = ID_SHOW_EVENTS,
                                   .checkable = true,
                                   .separator_before = true});
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Settings,
                                   .order = 310,
                                   .command_id = ID_HIDE_EVENTS,
                                   .checkable = true});
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Settings,
                                   .order = 320,
                                   .command_id = ID_EVENT_FLASH_WINDOW,
                                   .checkable = true});
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Settings,
                                   .order = 330,
                                   .command_id = ID_EVENT_PLAY_SOUND,
                                   .checkable = true});
  // Beside the tone, because they are the two annunciators of the same edge.
  // The command carries its own enabled-predicate — `speech_service.is_ok()` —
  // so on a build with no voice the item is drawn disabled rather than absent,
  // which is the honest signal: the option exists, this platform cannot serve
  // it.
  ui_command_registry.AddMenuItem({.menu_id = MainMenuId::Settings,
                                   .order = 340,
                                   .command_id = ID_OPT_SPEECH,
                                   .checkable = true});
}

}  // namespace

MainWindowModule::MainWindowModule(MainWindowModuleContext&& context)
    : MainWindowModuleContext{std::move(context)} {
  scada::base::Check(scada_services_.session_service);

  default_node_commands_.AddHandler(
      std::bind_front(&::ExecuteDefaultNodeCommand, executor_));

  main_window_manager_ =
      std::make_unique<MainWindowManager>(MainWindowManagerContext{
          .profile_ = profile_,
          .main_window_factory_ =
              [this](int window_id) {
                return CreateMainWindow(MakeMainWindowContext(window_id));
              },
          .quit_handler_ = quit_handler_});

  RegisterMainWindowCommandActions(
      executor_, profile_, speech_service_, *scada_services_.session_service,
      *main_window_manager_, login_handler_, sign_out_handler_,
      global_commands_, ui_command_registry_);

  selection_command_router_ =
      std::make_shared<SelectionCommandRouter>(SelectionCommandRouterContext{
          .selection_commands_ = selection_commands_});

  // Opens windows.
  main_window_manager_->Init();

  event_dispatcher_ = std::make_unique<EventDispatcher>(EventDispatcherContext{
      .executor_ = executor_,
      .node_event_provider_ = node_event_provider_,
      .local_events_ = local_events_,
      .profile_ = profile_,
      .events_handler_ = [this](bool has_events) { OnEvents(has_events); },
      .action_manager_ = ui_command_registry_.action_manager(),
      .speech_service_ = &speech_service_});

  singletons_.emplace(std::make_shared<PageCommands>(
      PageCommandsContext{executor_, global_commands_, ui_command_registry_,
                          profile_, *main_window_manager_}));
}

MainWindowModule::~MainWindowModule() {}

MainWindowContext MainWindowModule::MakeMainWindowContext(int window_id) {
  auto main_command_router_factory = [this](MainWindowInterface& main_window,
                                            DialogService& dialog_service) {
    scada::base::Check(scada_services_.session_service);
    return std::make_unique<MainWindowCommandRouter>(
        MainWindowCommandRouterContext{executor_, main_window, dialog_service,
                                       *scada_services_.session_service,
                                       global_commands_});
  };

  auto main_menu_factory =
      [this](MainWindowInterface& main_window, DialogService& dialog_service,
             ViewManager& view_manager, CommandHandler& global_commands,
             scada::aui::MenuModel& context_menu_model) {
        scada::base::Check(scada_services_.session_service);

        return std::make_unique<MainMenuModel>(MainMenuContext{
            .executor_ = executor_,
            .main_window_manager_ = *main_window_manager_,
            .main_window_ = main_window,
            .favourites_ = favourites_,
            .file_cache_ = file_cache_,
            .admin_ = scada_services_.session_service->HasAccessRight(
                scada::AccessRight::kConfigure),
            .profile_ = profile_,
            .view_manager_ = view_manager,
            .command_handler_ = global_commands,
            .dialog_service_ = dialog_service,
            .context_menu_model_ = context_menu_model,
            .commands_ = global_commands_,
            .ui_command_registry_ = ui_command_registry_});
      };

  auto context_menu_factory = [this](MainWindowInterface& main_window,
                                     CommandHandler& command_handler) {
    return std::make_unique<ContextMenuModel>(
        main_window, ui_command_registry_.command_manager(), command_handler);
  };

  scada::base::Check(scada_services_.session_service);

  auto status_bar_model =
      StatusBarModelBuilder{executor_,
                            *scada_services_.session_service,
                            node_event_provider_,
                            local_events_,
                            node_service_,
                            profile_,
                            frame_capture_registry_,
                            display_selection_registry_,
                            other_servers_}
          .Build();

  auto connection_info_provider = [this] {
    scada::base::Check(scada_services_.session_service);
    return scada_services_.session_service->GetHostName();
  };

  // The method-call path the device-diagnostics panel's link action rides on.
  // Routed through the task manager, like every other client-initiated call, so
  // the operator sees progress and a result rather than a button that appears
  // to do nothing while an asynchronous reconnect runs.
  auto call_node_method = [this](const NodeRef& node,
                                 const scada::NodeId& method_id) {
    // PostTask returns a lazy awaitable — spawn it detached so the task
    // actually runs; the task manager reports completion itself.
    CoSpawn(
        executor_,
        [this, node, method_id,
         title = ToString16(node.display_name())]() mutable -> Awaitable<void> {
          (void)co_await task_manager_.PostTask(
              std::move(title), [node, method_id]() -> scada::CoStatus {
                co_return co_await node.scada_node().call(method_id);
              });
        });
  };

  auto has_call_permission = [this] {
    scada::base::Check(scada_services_.session_service);
    return scada_services_.session_service->HasPermission(
        scada::Permission::kCall);
  };

  return MainWindowContext{
      executor_, ui_command_registry_, window_id, node_command_handler_,
      file_manager_, *main_window_manager_, profile_,
      /*opened_view_factory=*/
      std::bind_front(&MainWindowModule::CreateOpenedView, this),
      main_command_router_factory, selection_command_router_,
      std::move(status_bar_model), context_menu_factory, main_menu_factory,
      connection_info_provider, progress_host_, &node_service_,
      scada_services_.attribute_service, scada_services_.session_service,
      std::move(call_node_method), std::move(has_call_permission),
      /*has_pending_events=*/
      [this] { return HasPendingEvents(node_event_provider_, local_events_); },
      selection_panel_registry_};
}

void MainWindowModule::OnEvents(bool has_events) {
  for (MainWindow& main_window : main_window_manager_->main_windows()) {
    main_window.UpdateEventsPane();
    main_window.SetWindowFlashing(has_events && profile_.event_flash_window);
  }
}

std::unique_ptr<OpenedView> MainWindowModule::CreateOpenedView(
    MainWindow& main_window,
    WindowDefinition& window_def) {
  // TODO: Add a UT. Ensure the controller is properly initialized.

  const auto* window_info = FindWindowInfoByName(window_def.type);
  if (!window_info) {
    BOOST_LOG_TRIVIAL(error)
        << "Window type " << window_def.type << " not found.";
    return nullptr;
  }

  // Initialize defaults.
  if (window_def.size.empty() && !window_info->size.empty()) {
    window_def.size = window_info->size;
  }

  auto opened_view = std::make_unique<OpenedView>(OpenedViewContext{
      .executor_ = executor_,
      .main_window_ = &main_window,
      .window_info_ = *window_info,
      .window_def_ = window_def,
      .dialog_service_ = main_window.GetDialogService(),
      .controller_factory_ = controller_factory_,
      .popup_menu_handler_ =
          std::bind_front(&MainWindow::ShowPopupMenu, &main_window),
      .default_node_command_handler_ = std::bind_front(
          &MainWindow::ExecuteDefaultNodeCommand, &main_window)});

  // Without a trace here the page would simply miss a window. Both an
  // unregistered type and an admin gate the session does not pass end so.
  if (const std::expected<void, std::string> result = opened_view->Init();
      !result) {
    BOOST_LOG_TRIVIAL(error) << "Failed to create view " << window_def.type
                             << ": " << result.error();
    return nullptr;
  }

  scada::base::Check(scada_services_.session_service);

  auto opened_view_commands =
      std::make_unique<OpenedViewCommandRouter>(OpenedViewCommandRouterContext{
          .executor_ = executor_,
          .selection_command_router_ = selection_command_router_});

  // Must be called after `OpenedView::Init` is called, so it creates the
  // controller.
  opened_view_commands->SetContext(opened_view.get());
  auto* opened_view_ptr = opened_view.get();
  auto& dialog_service = main_window.GetDialogService();
  opened_view_commands->AddCommandHandlers(
      opened_view_commands_.CreateCommandHandlers(
          OpenedViewCommandFactoryContext{
              .executor_ = executor_,
              .dialog_service_ = dialog_service,
              .session_service_ = *scada_services_.session_service,
              .node_service_ = node_service_,
              .task_manager_ = task_manager_,
              .local_events_ = local_events_,
              .profile_ = profile_,
              .create_tree_ = create_tree_,
              .controller_ = opened_view_ptr->controller(),
              .print_service_ = print_service_,
              .export_model_getter_ =
                  [opened_view_ptr] {
                    return opened_view_ptr->controller().GetExportModel();
                  },
              .image_export_model_getter_ =
                  [opened_view_ptr] {
                    return opened_view_ptr->controller().GetImageExportModel();
                  },
              .time_model_getter_ =
                  [opened_view_ptr] {
                    return opened_view_ptr->controller().GetTimeModel();
                  },
              .window_title_getter_ =
                  [opened_view_ptr] {
                    return opened_view_ptr->GetWindowTitle();
                  },
              .print_view_handler_ =
                  [opened_view_ptr](PrintService& print_service) {
                    opened_view_ptr->Print(print_service);
                  },
              // Captures the main window, not the opened view: the handler
              // runs after the create command's server round trips, by which
              // time the operator may have closed the view that issued it --
              // or the window, hence the reference that turns null.
              .created_node_handler_ = [this,
                                        main_window = main_window.GetRef()](
                                           NodeRef node) -> Awaitable<void> {
                auto def = co_await MakeWindowDefinitionAsync(
                    executor_, &kNodePropertyWindowInfo, node,
                    /*expand_groups=*/false);
                if (MainWindowInterface* window = main_window.get())
                  co_await ::OpenView(window, def, true);
                co_return;
              }}));

  opened_view->commands = std::move(opened_view_commands);

  return opened_view;
}
