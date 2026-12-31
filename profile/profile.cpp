#include "profile/profile.h"

#include "profile/profile_envelope.h"

#include "aui/translation.h"
#include "base/boost_log.h"
#include "base/client_paths.h"
#include "base/excel.h"
#include "base/format.h"
#include "base/path_service.h"
#include "base/time_utils.h"
#include "base/utils.h"
#include "base/value_util.h"
#include "common/formula_util.h"
#include "model/node_id_util.h"
#include "model/scada_node_ids.h"

#include <exception>
#include <system_error>

namespace {

void LoadMainWindowDef(MainWindowDef& main_window,
                       const boost::json::value& data) {
  const int inval = (unsigned)(-1) / 2;
  int left = GetInt(data, "left", inval);
  int top = GetInt(data, "top", inval);
  int width = GetInt(data, "width", inval);
  int height = GetInt(data, "height", inval);
  if (left != inval && top != inval && width != inval && height != inval) {
    main_window.bounds = {left, top, width, height};
  }
  if (GetBool(data, "maximized", false)) {
    main_window.state = MainWindowDef::State::kMaximized;
  }
  main_window.status_bar = GetBool(data, "statusBar", true);
  main_window.inspector = GetBool(data, "inspector", true);
  main_window.page_id = GetInt(data, "page", 0);
  main_window.pane_mode = GetString(data, "paneMode", "");
}

// The window-item attributes that hold a node reference or a formula: `path`
// (every view's item, written by `MakeNodeIdFormula` or `NodeIdToScadaString`)
// and a sheet cell's `text` when it is a formula (`=…`).
void RewriteWindowItem(
    boost::json::value& item,
    const std::function<std::string(std::string_view)>& rewrite) {
  auto* object = item.if_object();
  if (!object)
    return;
  if (auto* path = object->if_contains("path"); path && path->is_string()) {
    *path = rewrite(std::string_view{path->as_string()});
  }
  if (auto* text = object->if_contains("text");
      text && text->is_string() && text->as_string().starts_with('=')) {
    *text = rewrite(std::string_view{text->as_string()});
  }
}

}  // namespace

// MainWindowDef

MainWindowDef::MainWindowDef() {}

// Profile

Profile::Profile() {}

void Profile::SetNamespaceLookups(NamespaceIndexForUri index_for_uri,
                                  NamespaceUriForIndex uri_for_index) {
  namespace_index_for_uri_ = std::move(index_for_uri);
  namespace_uri_for_index_ = std::move(uri_for_index);
}

void Profile::SetServerLookups(NamespaceIndexForServerUri index_for_server_uri,
                               ServerUriForIndex server_uri_for_index) {
  namespace_index_for_server_uri_ = std::move(index_for_server_uri);
  server_uri_for_index_ = std::move(server_uri_for_index);
}

namespace {

scada::NodeIdLookups MakeLookups(const Profile& profile) {
  return {.index_for_uri = profile.namespace_index_for_uri(),
          .uri_for_index = profile.namespace_uri_for_index(),
          .index_for_server_uri = profile.namespace_index_for_server_uri(),
          .server_uri_for_index = profile.server_uri_for_index()};
}

}  // namespace

std::string Profile::StoreNodeId(const scada::NodeId& node_id) const {
  return scada::NodeIdToStoredString(node_id, MakeLookups(*this));
}

scada::NodeId Profile::LoadNodeId(std::string_view text) const {
  return scada::NodeIdFromStoredString(text, MakeLookups(*this));
}

void Profile::RewritePageReferences(boost::json::value& page,
                                    bool to_stored) const {
  const scada::NodeIdLookups lookups = MakeLookups(*this);
  const auto rewrite = [&](std::string_view formula) {
    return to_stored ? FormulaReferencesToStored(formula, lookups)
                     : FormulaReferencesFromStored(formula, lookups);
  };
  auto* page_object = page.if_object();
  auto* windows = page_object ? page_object->if_contains("windows") : nullptr;
  if (!windows || !windows->is_array())
    return;
  for (boost::json::value& window : windows->as_array()) {
    auto* window_object = window.if_object();
    auto* items = window_object ? window_object->if_contains("items") : nullptr;
    if (!items || !items->is_array())
      continue;
    for (boost::json::value& item : items->as_array())
      RewriteWindowItem(item, rewrite);
  }
}

void Profile::Load() {
  BOOST_LOG_TRIVIAL(info) << "Load profile";

  const std::expected<std::filesystem::path, std::string> path = GetFilePath();
  if (!path) {
    file_unavailable_ = true;
    BOOST_LOG_TRIVIAL(error) << "Profile load error " << path.error();
    return;
  }

  std::string error_message;
  if (auto data = LoadJsonFromFile(*path, &error_message)) {
    Load(*data);
  } else {
    BOOST_LOG_TRIVIAL(error) << "Profile load error " << error_message;
  }

  BOOST_LOG_TRIVIAL(info) << "Profile loaded";
}

void Profile::Load(const boost::json::value& document) {
  // Valid JSON that is not an object -- `[]`, `null`, `1`, `"x"` -- must not
  // become `data_`. Every reader guards is_object(), but SerializeToValue and
  // the registered serializers write through as_object(), which throws on
  // anything else, and Save() runs from ~ClientApplication. Keeping the
  // default empty object makes every downstream as_object() hold by
  // construction; the bad file is overwritten with a proper object on exit.
  if (!document.is_object()) {
    BOOST_LOG_TRIVIAL(error)
        << "Profile root is not a JSON object; ignoring the stored profile";
    return;
  }

  // A profile can arrive in either shape: this client's own flat document, or
  // the envelope both clients share on the server, whose Qt section holds that
  // same flat document. Unwrapping here rather than at each call site means a
  // profile opens whichever way it was stored, and -- more to the point -- an
  // envelope reaching a reader that expected flat is silent: every key below
  // would simply miss, the profile would load empty, and Save() would then
  // write that emptiness back over the real one.
  const boost::json::value unwrapped = profile_envelope::Unwrap(document);
  if (!unwrapped.is_object()) {
    BOOST_LOG_TRIVIAL(error)
        << "Profile envelope holds no object; ignoring the stored profile";
    return;
  }
  const boost::json::value& data = unwrapped;

  // The FLAT document, never the envelope. `data_` is this client's
  // forward-compat carry-over and `SerializeToValue` writes its known keys back
  // over it, so an envelope here would put `showWriteOk` beside `web` and hand
  // the result to whoever saves next. The envelope's other sections are
  // remembered by the caller that read them -- see `ClientApplication` -- since
  // preserving them is a property of the round trip, not of this object.
  data_ = data;

  // common settings
  show_write_ok = GetBool(data, "showWriteOk", show_write_ok);
  event_auto_show = GetBool(data, "showEvents", event_auto_show);
  event_auto_hide = GetBool(data, "hideEvents", event_auto_hide);
  event_flash_window = GetBool(data, "flashOnEvents", event_flash_window);
  event_play_sound = GetBool(data, "soundOnEvents", event_play_sound);
  speech_enabled = GetBool(data, "speech", speech_enabled);
  inspector_always = GetBool(data, "inspectorAlways", inspector_always);

  modus.topology = GetBool(data, "topology", modus.topology);
  // A "modus2" key written by an older client is read by nothing now --
  // backlog 491 retired the flag it fed. It is not dropped either:
  // SerializeToValue starts from `data_`, so an unrecognised key survives the
  // round trip rather than being deleted from somebody's profile by a client
  // that simply stopped knowing about it.

  // window settings
  if (auto* list = GetList(data, "windows")) {
    for (const auto& wine : *list) {
      MainWindowDef def;
      LoadMainWindowDef(def, wine);
      if (def.id == 0 || main_windows.contains(def.id))
        def.id = CreateWindowId();
      main_windows[def.id] = def;
    }
  }

  // pages root
  if (auto* pagese = GetList(data, "pages")) {
    for (const auto& stored_pagee : *pagese) {
      boost::json::value pagee = stored_pagee;
      RewritePageReferences(pagee, /*to_stored=*/false);
      Page page;
      try {
        page.Load(pagee);
      } catch (HRESULT err) {
        BOOST_LOG_TRIVIAL(error)
            << "Error " << static_cast<int>(err) << " on load page " << page.id;
        page.id = 0;
      }
      if (page.id)
        pages[page.id] = page;
    }
  }

  // out-of-page
  if (auto* out_pagese = data.is_object()
                             ? data.as_object().if_contains("floatingWindows")
                             : nullptr) {
    boost::json::value out_page = *out_pagese;
    RewritePageReferences(out_page, /*to_stored=*/false);
    out_wins.Load(out_page);
  }

  if (auto* event_journal = FindDict(data, "eventJournal")) {
    if (auto* state = FindDict(*event_journal, "defaultState"))
      this->event_journal.default_state = *state;
  }

  if (auto* graphe = FindDict(data, "graph")) {
    Deserialize(GetString(*graphe, "def_span"), graph_view.default_span);
    if (auto default_color = GetString(*graphe, "def_color");
        !default_color.empty())
      graph_view.default_color = scada::aui::StringToColor(default_color);
    graph_view.default_width = GetInt(*graphe, "def_weight", 1);
    graph_view.default_scroll_bar = GetBool(*graphe, "def_scroll_bar", 1);
  }

  if (auto* node = FindDict(data, "timeRangeDialog")) {
    time_range_dialog.width = GetInt(*node, "width", 0);
    time_range_dialog.height = GetInt(*node, "height", 0);
  }

  if (auto* node = FindDict(data, "nodeTable")) {
    node_table.default_sort_property_id =
        LoadNodeId(GetString(*node, "sort-property-id"));
  }

  if (auto* node = FindDict(data, "timedData"))
    timed_data.mirrored = GetBool(*node, "mirrored");
}

void Profile::Save() {
  if (file_unavailable_) {
    BOOST_LOG_TRIVIAL(error) << "Profile not saved: its file was unavailable "
                                "when it was to be loaded";
    return;
  }

  BOOST_LOG_TRIVIAL(info) << "Save profile";

  // The writers and serializers are registered by modules that read
  // `data_` back through as_object(), which throws. This is called from a
  // destructor, so nothing may escape.
  try {
    auto data = SaveToValue();

    const std::expected<std::filesystem::path, std::string> path =
        GetFilePath();
    if (!path)
      BOOST_LOG_TRIVIAL(error) << "Profile save error: " << path.error();
    else if (SaveJsonToFile(data, *path))
      BOOST_LOG_TRIVIAL(info) << "Profile saved";
    else
      BOOST_LOG_TRIVIAL(error) << "Profile save error";
  } catch (const std::exception& e) {
    BOOST_LOG_TRIVIAL(error) << "Profile save error: " << e.what();
  }
}

boost::json::value Profile::SaveToValue() {
  for (const Writer& writer : writers_) {
    writer(*this);
  }

  return SerializeToValue();
}

boost::json::value Profile::SerializeToValue() const {
  boost::json::value data = data_;

  // common settings
  SetKey(data, "showWriteOk", show_write_ok);
  SetKey(data, "showEvents", event_auto_show);
  SetKey(data, "hideEvents", event_auto_hide);
  SetKey(data, "flashOnEvents", event_flash_window);
  SetKey(data, "soundOnEvents", event_play_sound);
  SetKey(data, "speech", speech_enabled);
  SetKey(data, "inspectorAlways", inspector_always);

  SetKey(data, "topology", modus.topology);

  // window settings
  {
    boost::json::array list;
    for (const auto& [id, main_window] : main_windows) {
      boost::json::value wine{boost::json::object{}};
      SetKey(wine, "id", main_window.id);
      SetKey(wine, "left", main_window.bounds.x());
      SetKey(wine, "top", main_window.bounds.y());
      SetKey(wine, "width", main_window.bounds.width());
      SetKey(wine, "height", main_window.bounds.height());
      if (main_window.state == MainWindowDef::State::kMaximized) {
        SetKey(wine, "maximized", true);
      }
      SetKey(wine, "statusBar", main_window.status_bar);
      SetKey(wine, "inspector", main_window.inspector);
      SetKey(wine, "page", main_window.page_id);
      if (!main_window.pane_mode.empty())
        SetKey(wine, "paneMode", main_window.pane_mode);
      list.emplace_back(std::move(wine));
    }
    data.as_object()["windows"] = std::move(list);
  }

  // pages root
  {
    boost::json::array list;
    for (const auto& [_, page] : pages) {
      boost::json::value pagee = page.Save(false);
      RewritePageReferences(pagee, /*to_stored=*/true);
      list.emplace_back(std::move(pagee));
    }
    data.as_object()["pages"] = std::move(list);
  }

  // out-of-page
  {
    boost::json::value out_page = out_wins.Save(true);
    RewritePageReferences(out_page, /*to_stored=*/true);
    data.as_object()["floatingWindows"] = std::move(out_page);
  }

  // Event Journal
  {
    boost::json::value value{boost::json::object{}};
    value.as_object()["defaultState"] = event_journal.default_state;
    data.as_object()["eventJournal"] = std::move(value);
  }

  // GraphView
  {
    boost::json::value graphe{boost::json::object{}};
    SetKey(graphe, "def_span", SerializeToString(graph_view.default_span));
    SetKey(graphe, "def_color",
           scada::aui::ColorToString(graph_view.default_color));
    SetKey(graphe, "def_weight", graph_view.default_width);
    SetKey(graphe, "def_scroll_bar", graph_view.default_scroll_bar);
    data.as_object()["graph"] = std::move(graphe);
  }

  // TimeRangeDialog
  {
    boost::json::value node{boost::json::object{}};
    SetKey(node, "width", time_range_dialog.width);
    SetKey(node, "height", time_range_dialog.height);
    data.as_object()["timeRangeDialog"] = std::move(node);
  }

  // NodeTable
  {
    boost::json::value node{boost::json::object{}};
    if (!node_table.default_sort_property_id.is_null()) {
      SetKey(node, "sort-property-id",
             StoreNodeId(node_table.default_sort_property_id));
    }
    data.as_object()["nodeTable"] = std::move(node);
  }

  // TimedData
  {
    boost::json::value node{boost::json::object{}};
    SetKey(node, "mirrored", timed_data.mirrored);
    data.as_object()["timedData"] = std::move(node);
  }

  for (const auto& serializer : serializers_) {
    serializer(data);
  }

  return data;
}

std::expected<std::filesystem::path, std::string> Profile::GetFilePath() const {
  std::filesystem::path path;
  if (!scada::base::PathService::Get(client::DIR_PRIVATE, &path) ||
      path.empty()) {
    return std::unexpected{"Cannot resolve client profile directory"};
  }
  if (file_suffix_.empty())
    return path / "profile.json";
  return path / ("profile-" + file_suffix_ + ".json");
}

bool Profile::HasFile() {
  const std::expected<std::filesystem::path, std::string> path = GetFilePath();
  if (!path) {
    file_unavailable_ = true;
    return false;
  }
  std::error_code ec;
  return std::filesystem::is_regular_file(*path, ec);
}

void Profile::SetAccountKey(std::string_view account_key) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  file_suffix_.clear();
  for (const char c : account_key) {
    const auto byte = static_cast<unsigned char>(c);
    if ((byte >= '0' && byte <= '9') || (byte >= 'A' && byte <= 'Z') ||
        (byte >= 'a' && byte <= 'z')) {
      file_suffix_ += c;
    } else {
      file_suffix_ += '_';
      file_suffix_ += kHex[byte >> 4];
      file_suffix_ += kHex[byte & 0xF];
    }
  }
}

Page& Profile::AddPage(const Page& page) {
  int page_id = 1;
  while (pages.contains(page_id)) {
    page_id++;
  }

  auto [iter, ok] = pages.try_emplace(page_id, page);

  Page& new_page = iter->second;
  new_page.id = page_id;

  // Land a new page at the end of the operator's order rather than wherever
  // its id happens to sort. `order` is only meaningful once something has been
  // reordered, so leave it 0 while every page is still unordered.
  int max_order = 0;
  for (const auto& [existing_id, existing] : pages)
    max_order = std::max(max_order, existing.order);
  if (max_order != 0)
    new_page.order = max_order + 1;

  if (new_page.title.empty()) {
    new_page.title = Translate("Page ") + WideFormat(page_id);
  }

  return new_page;
}

int Profile::CreateWindowId() {
  int new_id = 1;
  while (main_windows.contains(new_id)) {
    ++new_id;
  }
  return new_id;
}

MainWindowDef& Profile::GetMainWindow(int main_window_id) {
  MainWindowDef& window = main_windows[main_window_id];
  window.id = main_window_id;
  return window;
}

MainWindowDef* Profile::FindMainWindow(int main_window_id) {
  auto i = main_windows.find(main_window_id);
  return i != main_windows.end() ? &i->second : nullptr;
}
