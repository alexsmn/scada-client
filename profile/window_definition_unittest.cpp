#include "profile/window_definition.h"

#include "aui/test/app_environment.h"
#include "controller/window_info.h"

#include <gmock/gmock.h>

#include "base/debug_util.h"

#include <QCoreApplication>
#include <QTranslator>
#include <string_view>

namespace {

// Answers one source string, the way the installed Russian catalog would.
class OneEntryTranslator final : public QTranslator {
 public:
  QString translate(const char* context,
                    const char* source_text,
                    const char* disambiguation,
                    int n) const override {
    return std::string_view{source_text} == "Properties"
               ? QStringLiteral("Свойства")
               : QString{};
  }
};

TEST(WindowDefinitionTest, TitleOfAWindowOfASubjectIsTranslated) {
  AppEnvironment app_env;
  OneEntryTranslator translator;
  QCoreApplication::installTranslator(&translator);
  const std::u16string title =
      MakeWindowTitle({.title = u"Properties"}, u"Насос 1");
  QCoreApplication::removeTranslator(&translator);

  EXPECT_EQ(title, u"Свойства: Насос 1");
}

}  // namespace
