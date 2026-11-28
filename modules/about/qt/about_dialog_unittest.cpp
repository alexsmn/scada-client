#include "modules/about/about_dialog.h"

#include "modules/about/about_info.h"

#include "aui/qt/dialog_service_impl_qt.h"
#include "aui/test/app_environment.h"
#include "node_service/node_service_mock.h"
#include "scada/session_service_mock.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <QApplication>
#include <QDialog>
#include <QLabel>

namespace {

// The About box states the client's own version. It printed common's
// project.h version instead, so the 2.6.11 client called itself «2.6.0»
// (2026-11-28).
TEST(AboutDialogTest, CollectsTheClientsOwnVersion) {
  AppEnvironment app_env;
  testing::NiceMock<scada::MockSessionService> session_service;
  testing::NiceMock<MockNodeService> node_service;

  const AboutInfo info = CollectAboutInfo(session_service, node_service);
  EXPECT_EQ(info.version, std::u16string{u"" SCADA_CLIENT_VERSION});
}

// A commit hash and an endpoint are shown whole, on one line. Wrapped, the
// form sized their row from a one-line hint and the native macOS style cut
// the second line off (2026-11-28).
TEST(AboutDialogTest, MachineTextStaysOnOneLine) {
  AppEnvironment app_env;
  DialogServiceImplQt dialog_service;
  const QString endpoint =
      QStringLiteral("opc.tcp://substation-north.telecontrol.local:4840");
  ShowAboutDialog(dialog_service, AboutInfo{.product = u"Telecontrol SCADA",
                                            .version = u"2.6.11",
                                            .server = endpoint.toStdU16String(),
                                            .user = u"operator1",
                                            .has_session = true,
                                            .connected = true});
  QApplication::processEvents();

  QLabel* server = nullptr;
  QDialog* dialog = nullptr;
  for (QWidget* widget : QApplication::topLevelWidgets()) {
    if (auto* d = qobject_cast<QDialog*>(widget); d && d->isVisible()) {
      dialog = d;
      for (QLabel* label : d->findChildren<QLabel*>()) {
        if (label->text() == endpoint)
          server = label;
      }
    }
  }
  ASSERT_NE(dialog, nullptr);
  ASSERT_NE(server, nullptr);
  EXPECT_FALSE(server->wordWrap());
  EXPECT_GE(server->width(), server->sizeHint().width());

  dialog->reject();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

// Regression: ShowAboutDialog handed its dialog to a lazy Awaitable-returning
// helper and discarded the result, so the never-started coroutine destroyed
// the dialog and Help → About… silently did nothing.
TEST(AboutDialogTest, ShowAboutDialogShowsTheDialog) {
  AppEnvironment app_env;
  DialogServiceImplQt dialog_service;

  ShowAboutDialog(dialog_service, AboutInfo{.product = u"Telecontrol SCADA",
                                            .version = u"2.6.0"});
  QApplication::processEvents();

  QDialog* visible = nullptr;
  for (QWidget* widget : QApplication::topLevelWidgets()) {
    if (widget->isVisible()) {
      if (auto* dialog = qobject_cast<QDialog*>(widget))
        visible = dialog;
    }
  }
  ASSERT_NE(visible, nullptr);

  visible->reject();
  // The dialog deleteLater's itself on finish; flush the DeferredDelete
  // event so the fixture tears down with no dangling top-level widget.
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

}  // namespace
