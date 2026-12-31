#pragma once

#include "aui/color.h"
#include "aui/rect.h"
#include "base/lifetime.h"
#include "base/time/time.h"
#include "profile/page.h"
#include "resources/common_resources.h"
#include "scada/date_time.h"
#include "scada/node_id.h"

#include <boost/json.hpp>
#include <boost/signals2/signal.hpp>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

struct MainWindowDef {
  MainWindowDef();

  enum class State { kNormal, kMaximized, kMinimized };

  int id = 0;
  scada::aui::Rect bounds;
  State state = State::kNormal;
  int page_id = 0;
  bool status_bar = true;
  // Off once the operator closed the Inspector, which then stays closed until
  // they open it again. Whether an open one is on screen is another question;
  // see InspectorVisibility.
  bool inspector = true;
  // The activity rail's selected left-pane mode, as a `PaneMode::key`. Empty
  // means "never chosen" — the window infers one from the page it opens.
  // Stored as a string, not an enum, so a value written by another build
  // degrades to the default instead of selecting the wrong mode.
  std::string pane_mode;
};

class Profile {
 public:
  // The shapes of scada::NamespaceIndexForUri and scada::NamespaceUriForIndex
  // (model/node_id_util.h), spelled out: not every consumer of this header
  // reaches the model library.
  using NamespaceIndexForUri =
      std::function<std::optional<scada::NamespaceIndex>(std::string_view)>;
  using NamespaceUriForIndex =
      std::function<std::optional<std::string>(scada::NamespaceIndex)>;
  // And of scada::NamespaceIndexForServerUri and scada::ServerUriForIndex.
  using NamespaceIndexForServerUri =
      std::function<std::optional<scada::NamespaceIndex>(std::string_view,
                                                         std::string_view)>;
  using ServerUriForIndex =
      std::function<std::optional<std::string>(scada::NamespaceIndex)>;

  using PageMap = std::map<int, Page>;

  Profile();

  Profile(const Profile&) = delete;
  Profile& operator=(const Profile&) = delete;

  Page& AddPage(const Page& page);

  int CreateWindowId();
  MainWindowDef& GetMainWindow(int main_window_id);
  MainWindowDef* FindMainWindow(int main_window_id);

  PageMap pages;

  Page trash;

  Page out_wins;  // windows out-of-page

  scada::aui::Color bad_value_color = scada::aui::Rgba{192, 192, 192};
  scada::aui::Color alarm_color = scada::aui::ColorCode::Yellow;

  struct EventJournal {
    boost::json::value default_state;
  };

  EventJournal event_journal;

  // The events panel's «Важность» threshold on the 1-1000 scale; 1
  // (`scada::kSeverityMin`) shows everything. It filters the panel's own rows
  // and nothing else -- the counter, the tiles, escalation, flashing and the
  // global «Квитировать все» see every event (backlog 889). Stored as
  // `severityMin` by EventModule, which owns the 0-100 scale migration.
  unsigned event_panel_severity_min = 1;

  // Loads the profile from its file. A directory that cannot be resolved, or a
  // file that cannot be read, is logged and the profile keeps its state.
  void Load();
  // Whether the profile's file exists. False, too, when the profile directory
  // cannot be resolved -- there is then no file to load either way.
  [[nodiscard]] bool HasFile();

  // Keys the profile's file by a signed-in account instead of the one file per
  // OS user, so `Load()` and `Save()` use `profile-<key>.json`. Used when the
  // Server cannot hold the account's profile (a 2.5.7 Server, backlog 1014):
  // without it, the shared file hands one operator's alarm tone, severity
  // threshold and pages to whoever signs in next. Any byte that
  // is not an ASCII letter or digit is written as `_XX`, so the mapping from
  // account to file name is one-to-one and always a valid file name.
  void SetAccountKey(std::string_view account_key);

  // The signed-in connection's namespace lookups, which every node reference
  // the profile stores is written and read through: a namespace the model has
  // no short name for is stored by URI, in the OPC UA Part 6 `nsu=` form, so
  // that it reopens on the same node whatever index the next connection gives
  // that namespace (docs/product/foreign-node-references.md). Set before
  // `Load`. Without them only the model's canonical table is known, and a
  // reference to any other namespace is stored as `NS<n>`, as before.
  void SetNamespaceLookups(NamespaceIndexForUri index_for_uri,
                           NamespaceUriForIndex uri_for_index);

  // In a client holding several connections, how a reference naming its
  // server ("svu=") is read and when one is written
  // (docs/product/qt-client-multi-server.md, phase 4). Set before `Load`.
  // Without them a stored reference naming a server reads as nothing.
  void SetServerLookups(NamespaceIndexForServerUri index_for_server_uri,
                        ServerUriForIndex server_uri_for_index);

  const NamespaceIndexForServerUri& namespace_index_for_server_uri() const
      SCADA_LIFETIME_BOUND {
    return namespace_index_for_server_uri_;
  }
  const ServerUriForIndex& server_uri_for_index() const SCADA_LIFETIME_BOUND {
    return server_uri_for_index_;
  }

  const NamespaceIndexForUri& namespace_index_for_uri() const
      SCADA_LIFETIME_BOUND {
    return namespace_index_for_uri_;
  }
  const NamespaceUriForIndex& namespace_uri_for_index() const
      SCADA_LIFETIME_BOUND {
    return namespace_uri_for_index_;
  }

  // `node_id` as text to store in the profile (scada::NodeIdToStoredString).
  std::string StoreNodeId(const scada::NodeId& node_id) const;
  // Text the profile stored, read back (scada::NodeIdFromStoredString).
  scada::NodeId LoadNodeId(std::string_view text) const;

  // Writes the profile to its file. Never throws: it runs from
  // ~ClientApplication, where an escaping exception is std::terminate.
  void Save();

  // Loads from an already-parsed profile document, in either shape: this
  // client's flat document, or the shared envelope whose `qt.profile` section
  // holds one (see `profile_envelope.h`). A root that is not a JSON object is
  // rejected and the profile keeps its current state.
  void Load(const boost::json::value& document);

  // Serializes the current profile after running registered writers.
  boost::json::value SaveToValue();

  using MainWindows = std::map<int, MainWindowDef>;
  MainWindows main_windows;

  // display message box also in case if telecontrol is succeeded
  bool show_write_ok = true;
  // display event window on new events
  bool event_auto_show = true;
  // hide event window when empty
  bool event_auto_hide = true;
  // flash main window if there are any unacknowledged events
  bool event_flash_window = false;
  // Play a tone while an alarm stands escalated; saved as `soundOnEvents`.
  // On by default (backlog 552, decided 2026-11-23): a fresh profile must not
  // leave a new operator with a silent annunciator
  // (docs/client/ux/principles.md §3). Only an absent key takes this default;
  // a saved profile always writes the key, so an explicit choice is kept.
  bool event_play_sound = true;

  // announce new alarms aloud; saved as `speech` (backlog 1046)
  bool speech_enabled = true;

  // Keep the Inspector on screen with nothing selected; saved as
  // `inspectorAlways`.
  bool inspector_always = false;

  // Ask before sending a control command. Deliberately NOT saved:
  // `ClientApplication::LoadProfileAsync` builds a fresh Profile at every
  // sign-in, so confirmation is back on after each one, whatever the previous
  // session chose. The settings catalogue marks it `SettingScope::kSession`.
  bool control_confirmation = true;

  struct Modus {
    bool topology = true;
  };

  Modus modus;

  struct GraphView {
    scada::Duration default_span = std::chrono::hours(1);
    scada::aui::Color default_color = scada::aui::ColorCode::White;
    int default_width = 1;
    bool default_scroll_bar = true;
  };

  GraphView graph_view;

  struct TimeRangeDialog {
    int width = 0;
    int height = 0;
  };

  TimeRangeDialog time_range_dialog;

  struct NodeTableController {
    scada::NodeId default_sort_property_id;
  };

  NodeTableController node_table;

  struct TimedData {
    bool mirrored = false;
  };

  TimedData timed_data;

  const boost::json::value& data() const SCADA_LIFETIME_BOUND { return data_; }
  boost::json::value& data() SCADA_LIFETIME_BOUND { return data_; }

  using Writer = std::function<void(Profile& profile)>;

  void RegisterWriter(const Writer& writer) { writers_.emplace_back(writer); }

  using Serializer = std::function<void(boost::json::value& data)>;

  void RegisterSerializer(const Serializer& serializer) {
    serializers_.emplace_back(serializer);
  }

  template <class O>
  [[nodiscard]] boost::signals2::scoped_connection AddChangeObserver(
      O&& observer) {
    return profile_change_signal_.connect(std::forward<O>(observer));
  }

  void NotifyChange() { profile_change_signal_(); }

 private:
  boost::json::value SerializeToValue() const;

  // The file of this account's profile, or why there is none.
  std::expected<std::filesystem::path, std::string> GetFilePath() const;

  // Rewrites the node references in the window items of a serialized page, to
  // (`to_stored`) or from the stored `nsu=` form.
  void RewritePageReferences(boost::json::value& page, bool to_stored) const;

  NamespaceIndexForUri namespace_index_for_uri_;
  NamespaceUriForIndex namespace_uri_for_index_;
  NamespaceIndexForServerUri namespace_index_for_server_uri_;
  ServerUriForIndex server_uri_for_index_;

  // Empty for the shared per-OS-user file; see SetAccountKey.
  std::string file_suffix_;

  // Set when the profile's directory could not be resolved while looking for
  // its file. What is in memory is then not what the file holds, so Save()
  // must not write over it should the directory come back.
  bool file_unavailable_ = false;

  boost::json::value data_{boost::json::object{}};

  std::vector<Writer> writers_;
  std::vector<Serializer> serializers_;

  boost::signals2::signal<void()> profile_change_signal_;
};
