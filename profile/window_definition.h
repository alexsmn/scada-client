#pragma once

#include "aui/size.h"
#include "base/json.h"
#include "base/ostream_formatter.h"

#include <boost/json.hpp>
#include <filesystem>
#include <optional>
#include <vector>

struct WindowInfo;

class WindowItem {
 public:
  WindowItem() {}
  explicit WindowItem(std::string&& name);
  WindowItem(std::string&& name, boost::json::value&& attributes);

  WindowItem(const WindowItem& source);
  WindowItem& operator=(const WindowItem& source);

  WindowItem(WindowItem&& source) = default;
  WindowItem& operator=(WindowItem&& source) = default;

  bool name_is(std::string_view n) const;

  bool GetBool(std::string_view attr, bool default_value = false) const;
  int GetInt(std::string_view attr, int default_value = 0) const;
  std::string_view GetString(std::string_view attr,
                             std::string_view default_value = {}) const;
  std::u16string GetString16(std::string_view attr,
                             std::u16string_view default_value = {}) const;

  WindowItem& SetBool(std::string_view attr, bool value);
  WindowItem& SetInt(std::string_view attr, int value);
  WindowItem& SetString(std::string_view attr, std::string_view value);
  WindowItem& SetString(std::string_view attr, std::u16string_view value);

  template <class T>
  std::optional<T> Get() const;

  template <class T>
  WindowItem& Set(const T& value);

  WindowItem& Set(boost::json::value&& value);

  bool operator==(const WindowItem& other) const;

  std::string name;
  boost::json::value attributes{boost::json::object{}};
};

typedef std::vector<WindowItem> WindowItems;

// TODO: Remove the dependency from `WindowInfo`.
// TODO: Change to a struct.
class WindowDefinition {
 public:
  WindowDefinition() = default;
  explicit WindowDefinition(std::string_view type) : type{type} {}
  // TOOD: Remove the constructor.
  explicit WindowDefinition(const WindowInfo& window_info);
  WindowDefinition(const WindowDefinition& other);
  ~WindowDefinition();

  WindowDefinition& operator=(const WindowDefinition& other);

  std::u16string GetTitle(const WindowInfo& window_info) const;

  WindowDefinition& AddItem(WindowItem&& window_item);

  template <class T>
  WindowDefinition& AddItem(std::string&& name, T&& value);

  WindowItem& AddItem(std::string name);

  WindowItem* FindItem(const char* name);
  const WindowItem* FindItem(const char* name) const;
  void Clear();

  template <class T>
  std::optional<T> Get(const char* name) const;
  template <class T>
  void Set(const char* name, const T& value);

  int id = 0;
  std::string type;
  std::u16string title;
  std::filesystem::path path;
  scada::aui::Size size;
  bool visible = true;
  bool locked = false;

  WindowItems items;

  boost::json::value storage;

  WindowDefinition& set_title(std::u16string_view title) {
    this->title = std::u16string{title};
    return *this;
  }

  WindowDefinition& set_path(std::filesystem::path path) {
    this->path = std::move(path);
    return *this;
  }

  bool operator==(const WindowDefinition& other) const = default;
};

std::ostream& operator<<(std::ostream& stream, const WindowItem& window_item);

// std::format support (used by base::AsList element rendering, e.g. for
// WindowDefinition::items), delegating to the operator<< overload above.
template <>
struct std::formatter<WindowItem> : OStreamFormatter {};

std::ostream& operator<<(std::ostream& stream,
                         const WindowDefinition& window_definition);

#include "window_definition_util.h"

template <class T>
inline WindowDefinition& WindowDefinition::AddItem(std::string&& name,
                                                   T&& value) {
  // Constructed as a named local rather than as `WindowItem{...}.Set(...)`:
  // Set returns a reference, so the temporary form copy-constructs the local
  // from it, and cppcheck 2.21 also mis-reads that shape as accessMoved.
  WindowItem window_item{std::move(name)};
  window_item.Set(std::forward<T>(value));
  AddItem(std::move(window_item));
  return *this;
}

template <class T>
inline std::optional<T> WindowItem::Get() const {
  return FromJson<T>(attributes);
}

// The title of a window of this kind opened for `subject`, "Table: Pump 1", in
// the language of the client.
std::u16string MakeWindowTitle(const WindowInfo& window_info,
                               std::u16string_view subject);

template <class T>
inline WindowItem& WindowItem::Set(const T& value) {
  attributes = ToJson(value);
  return *this;
}

template <>
inline WindowItem& WindowItem::Set(const boost::json::value& value) {
  attributes = value;
  return *this;
}

inline WindowItem& WindowItem::Set(boost::json::value&& value) {
  attributes = std::move(value);
  return *this;
}

template <class T>
inline std::optional<T> WindowDefinition::Get(const char* name) const {
  auto* item = FindItem(name);
  return item ? item->Get<T>() : std::nullopt;
}

template <class T>
inline void WindowDefinition::Set(const char* name, const T& value) {
  AddItem(name).Set(value);
}
