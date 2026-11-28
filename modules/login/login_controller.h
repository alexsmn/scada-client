#pragma once

#include "base/any_executor.h"

#include "aui/dialog_service.h"
#include "base/awaitable.h"
#include "base/boost_log.h"
#include "base/secret_store.h"
#include "base/settings_store.h"
#include "scada/data_services_factory.h"
#include "scada/localized_text.h"

#include <filesystem>
#include <memory>
#include <optional>

namespace scada {
struct SessionConnectParams;
struct SessionSecuritySettings;
class SessionService;
class Status;
}  // namespace scada

class DialogService;

class LoginController : public std::enable_shared_from_this<LoginController> {
 public:
  // `secret_store` keeps the automatic-login password (backlog 1030). When it
  // is null the controller picks one: the platform store (DPAPI on Windows,
  // the Keychain on macOS) when `settings_store` is null too -- the
  // production case -- and a PlainSettingsSecretStore over the injected
  // settings otherwise, so the E2E suite's test-settings file keeps carrying
  // its password in the clear as it always has, and no harness ever reads or
  // writes the operator's real secret.
  LoginController(AnyExecutor executor,
                  DataServicesContext&& services_context,
                  DialogService& dialog_service,
                  std::shared_ptr<SettingsStore> settings_store = {},
                  std::shared_ptr<SecretStore> secret_store = {},
                  std::shared_ptr<SettingsStore> policy_store = {});

  void Login();

  // Decides whether the dialog signs in with the stored password without
  // waiting for the operator, and settles `auto_login` for the checkbox.
  //
  // Only an application start auto-submits (`at_startup`). Connecting again
  // after «Отключиться от сервера» is a handover between operators, and
  // auto-submitting there signed the previous operator straight back in
  // (backlog 934); the stored setting stays as it was, so the next start still
  // signs in automatically. `bypass_held` is the hold-a-key escape at start
  // (Ctrl, or Option on macOS; `LoginDialog` reads the keyboard): it turns
  // automatic login off, and the setting is saved off on the next successful
  // sign-in.
  bool ShouldAutoSubmit(bool at_startup, bool bypass_held);

  // Abandons the sign-in in progress: its result, when it arrives, is
  // ignored, and a session it managed to open is closed again. Lets the
  // operator stop an automatic login and sign in as someone else.
  void CancelLogin();

  // True from `Login()` until its result has been handled or cancelled.
  bool login_in_progress() const { return login_in_progress_; }

  void DeleteUserName(std::u16string_view user_name);

  std::function<void(DataServices services)> completion_handler;
  std::function<void()> error_handler;
  std::function<bool(const scada::Status& status)> login_failed_handler;

  std::vector<std::u16string> server_type_list;

  int server_type_index() const { return server_type_index_; }
  void SetServerTypeIndex(int index);

  std::u16string user_name;
  std::u16string password;
  std::string server_host;
  std::vector<std::u16string> user_list;
  // Automatic startup login is performed.
  bool auto_login = false;
  // False when the station's policy forbids automatic sign-in: a shared
  // control-room console must always ask who is signing in (decided
  // 2026-11-28). The dialog then hides the checkbox, nothing auto-submits, and
  // a stored password is forgotten. The policy is the machine-wide value
  // `DisableAutoLogin` (a REG_DWORD under HKEY_LOCAL_MACHINE on Windows, a
  // JSON boolean in the machine's policy file on macOS), which an operator
  // without administrator rights cannot change; see CreateStationPolicyStore.
  bool auto_login_allowed = true;

  // OPC UA endpoint security selection. Only meaningful for the OPC UA backend
  // (see IsSecuritySupported); other backends ignore it. `security_mode_index`
  // indexes `security_mode_list`: 0 = no security, 1 = most secure available
  // (discovery-driven), 2 = sign and encrypt.
  std::vector<std::u16string> security_mode_list;
  int security_mode_index = 0;
  std::string client_certificate_path;
  std::string client_private_key_path;

  // True when the currently selected backend understands the security settings
  // above (i.e. the OPC UA backend). Lets the dialog show/hide those fields.
  bool IsSecuritySupported() const;

  // This client's OPC UA PKI directory (opcua::ApplicationPki): its own
  // application instance certificate and the server certificates the user has
  // trusted or been asked about. The "OpcUaPkiDirectory" setting overrides the
  // per-user default, which is what the E2E suite does.
  const std::filesystem::path& pki_directory() const { return pki_directory_; }

 protected:
  void Connect(bool allow_remote_logoff);

  // Builds the SessionSecuritySettings from `security_mode_index` and the
  // certificate paths.
  scada::SessionSecuritySettings MakeSecuritySettings() const;

  void OnLoginResult(const scada::Status& status);
  void OnLoginCompleted();
  void OnLoginFailed(const scada::Status& status);

  // `attempt` is the `connect_attempt_` the connect was started under; a
  // result for any other attempt was cancelled and is discarded.
  static Awaitable<void> ConnectAsync(AnyExecutor executor,
                                      std::weak_ptr<LoginController> controller,
                                      scada::SessionService& session_service,
                                      scada::SessionConnectParams params,
                                      unsigned attempt);
  static Awaitable<void> CompleteLoginAsync(
      AnyExecutor executor,
      std::function<void(DataServices services)> completion_handler,
      DataServices services,
      std::optional<Awaitable<MessageBoxResult>> message);
  static Awaitable<void> PromptForceLogoffAsync(
      AnyExecutor executor,
      std::weak_ptr<LoginController> controller,
      Awaitable<MessageBoxResult> prompt);
  // Asks whether to trust the server certificate a secured connect refused
  // as untrusted, and reconnects if the user says yes. Returns false when
  // there is no refused certificate to ask about.
  bool PromptToTrustServerCertificate();
  static Awaitable<void> PromptTrustServerCertificateAsync(
      AnyExecutor executor,
      std::weak_ptr<LoginController> controller,
      std::filesystem::path certificate,
      Awaitable<MessageBoxResult> prompt);
  static Awaitable<void> ReportLoginErrorAsync(
      AnyExecutor executor,
      std::weak_ptr<LoginController> controller,
      Awaitable<MessageBoxResult> prompt);

  const AnyExecutor executor_;
  DataServicesContext services_context_;
  DialogService& dialog_service_;
  std::shared_ptr<SettingsStore> settings_store_;
  std::shared_ptr<SecretStore> secret_store_;

  bool login_message_ = false;
  bool login_in_progress_ = false;
  unsigned connect_attempt_ = 0;
  DataServices services_;

  std::string server_type_;
  int server_type_index_ = 0;

  struct ServerTypeData {
    std::string host;
  };

  std::vector<ServerTypeData> server_type_data_;

  std::filesystem::path pki_directory_;

 private:
  // The stored automatic-login password. A value left in the clear by a
  // release before backlog 1030 is moved into the secret store on first read:
  // stored protected, then erased from the settings. If it cannot be stored
  // protected, the plain value is kept and used, so an upgrade never loses a
  // working automatic login.
  std::u16string LoadStoredPassword();

  // Stores the password protected when automatic login is on, and erases it
  // when it is off. Either way no plain copy is left in the settings.
  void SaveStoredPassword();

  BoostLogger logger_{LOG_NAME("LoginController")};
};
