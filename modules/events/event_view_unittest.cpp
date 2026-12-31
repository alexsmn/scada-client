#include "events/event_view.h"

#include "aui/dialog_service.h"
#include "aui/qt/table.h"
#include "aui/test/app_environment.h"
#include "base/check.h"
#include "base/test/awaitable_test.h"
#include "controller/command_handler.h"
#include "controller/test/controller_environment.h"
#include "events/local_events.h"
#include "profile/window_definition.h"
#include "resources/common_resources.h"

#include "aui/translation.h"
#include "controller/contents_model.h"
#include <gmock/gmock.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QInputDialog>
#include <QListWidget>
#include <QMessageBox>
#include <QTableView>

using namespace testing;

namespace {

// The events panel (the docked Current-mode view) keeps its severity
// threshold on its own table model, starting from and writing back to the
// profile (`Profile::event_panel_severity_min`). It must never reach the
// fetcher, which every other alarm surface reads (backlog 889) -- so the
// provider here fails the test if anything sets its threshold.
class EventViewPanelSeverityTest : public Test {
 protected:
  void SetUp() override {
    EXPECT_CALL(env_.node_event_provider_, SetSeverityMin(_)).Times(0);
  }

  void CreateView() {
    view_ = std::make_unique<EventView>(env_.MakeControllerContext(),
                                        local_events_, /*is_panel=*/true);
    ui_view_ = view_->Init(WindowDefinition{});
    ASSERT_THAT(ui_view_, NotNull());
  }

  bool IsChecked(unsigned command_id) {
    CommandHandler* handler = view_->GetCommandHandler(command_id);
    EXPECT_THAT(handler, NotNull());
    return handler && handler->IsCommandChecked(command_id);
  }

  void Execute(unsigned command_id) {
    CommandHandler* handler = view_->GetCommandHandler(command_id);
    ASSERT_THAT(handler, NotNull());
    handler->ExecuteCommand(command_id);
  }

  AppEnvironment app_env_;
  ControllerEnvironment env_;
  LocalEvents local_events_;

  std::unique_ptr<EventView> view_;
  std::unique_ptr<UiView> ui_view_;
};

}  // namespace

// Backlog 847: a custom threshold (as restored from the profile's
// `severityMin`, or chosen with Custom...) must read as Custom, not All.
TEST_F(EventViewPanelSeverityTest, RestoredThresholdIsShownAsCustom) {
  env_.profile_.event_panel_severity_min = 500;
  CreateView();

  EXPECT_TRUE(IsChecked(ID_SEVERITY_CUSTOM));
  EXPECT_FALSE(IsChecked(ID_SEVERITY_ALL));
}

// Backlog 847: All must clear the threshold the panel saves, not only the
// filter on screen, or the next start restores the old one.
TEST_F(EventViewPanelSeverityTest, AllClearsTheSavedThreshold) {
  env_.profile_.event_panel_severity_min = 500;
  CreateView();

  Execute(ID_SEVERITY_ALL);

  EXPECT_EQ(env_.profile_.event_panel_severity_min,
            static_cast<unsigned>(scada::kSeverityMin));
  EXPECT_TRUE(IsChecked(ID_SEVERITY_ALL));
  EXPECT_FALSE(IsChecked(ID_SEVERITY_CUSTOM));
}

// A threshold off the scale is not applied, and the operator is told the scale.
TEST_F(EventViewPanelSeverityTest, ThresholdOffTheScaleIsRefused) {
  env_.profile_.event_panel_severity_min = 500;
  CreateView();
  Execute(ID_SEVERITY_CUSTOM);
  Drain(env_.executor_);
  auto* prompt = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
  ASSERT_THAT(prompt, NotNull());
  prompt->setTextValue(QStringLiteral("1001"));
  prompt->accept();
  Drain(env_.executor_);

  auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
  ASSERT_THAT(box, NotNull());
  EXPECT_EQ(box->text(), QStringLiteral("Enter a number from 1 to 1000."));
  box->accept();
  Drain(env_.executor_);

  EXPECT_EQ(env_.profile_.event_panel_severity_min, 500u);
}

// Backlog 727: the view can close while the threshold prompt is up.
TEST_F(EventViewPanelSeverityTest, ViewClosedUnderPromptChangesNothing) {
  env_.profile_.event_panel_severity_min = 500;
  CreateView();
  Execute(ID_SEVERITY_CUSTOM);
  Drain(env_.executor_);
  auto* prompt = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
  ASSERT_THAT(prompt, NotNull());
  prompt->setTextValue(QStringLiteral("700"));

  view_.reset();
  ui_view_.reset();
  prompt->accept();
  Drain(env_.executor_);

  EXPECT_EQ(env_.profile_.event_panel_severity_min, 500u);
}

TEST_F(EventViewPanelSeverityTest, DefaultThresholdIsAll) {
  CreateView();
  EXPECT_TRUE(IsChecked(ID_SEVERITY_ALL));
  EXPECT_FALSE(IsChecked(ID_SEVERITY_CUSTOM));
}

namespace {

// A view's objects, as the active data view publishes them.
class FakeContents final : public ContentsModel {
 public:
  explicit FakeContents(NodeIdSet items) : items_{std::move(items)} {}
  NodeIdSet GetContainedItems() const override { return items_; }

 private:
  NodeIdSet items_;
};

}  // namespace

// The pane's «Все / Это окно» scope (docs/client/ux/view-detail-
// consolidation.md, slice 2): a page that saved «Это окно» reopens scoped to
// the active view's objects and says so in its title; «Все» lists everything
// again and restores the plain title.
TEST_F(EventViewPanelSeverityTest, AViewScopeIsRestoredNamedAndCleared) {
  const scada::NodeId item{1, 5};
  FakeContents contents{NodeIdSet{item}};
  ON_CALL(env_.controller_delegate_, GetActiveContentsModel())
      .WillByDefault(Return(&contents));
  // Held for the whole test: the matcher keeps a view into it.
  const std::u16string scoped_title = Translate("Events: this view");
  const std::u16string plain_title = Translate("Events");
  EXPECT_CALL(env_.controller_delegate_,
              SetTitle(std::u16string_view{scoped_title}));

  WindowDefinition definition{};
  definition.AddItem("Scope").SetString("value", "view");
  view_ = std::make_unique<EventView>(env_.MakeControllerContext(),
                                      local_events_, /*is_panel=*/true);
  ui_view_ = view_->Init(definition);
  ASSERT_THAT(ui_view_, NotNull());

  auto* widget = static_cast<QWidget*>(ui_view_.get());
  auto* scope = widget->findChild<QComboBox*>("eventPanelScope");
  ASSERT_THAT(scope, NotNull());
  EXPECT_EQ(scope->currentIndex(), 1) << "«События этого окна»";

  WindowDefinition saved{};
  view_->Save(saved);
  EXPECT_THAT(saved.FindItem("Scope"), NotNull());

  EXPECT_CALL(env_.controller_delegate_,
              SetTitle(std::u16string_view{plain_title}));
  scope->setCurrentIndex(0);
  WindowDefinition cleared{};
  view_->Save(cleared);
  EXPECT_THAT(cleared.FindItem("Scope"), IsNull());
}

// The journal's area scope is a choice in its filter bar, not a sidebar
// beside the table (docs/client/ux/view-detail-consolidation.md, slice 4).
TEST_F(EventViewPanelSeverityTest, TheJournalsAreaChoiceIsInItsFilterBar) {
  view_ = std::make_unique<EventView>(env_.MakeControllerContext(),
                                      local_events_, /*is_panel=*/false);
  ui_view_ = view_->Init(WindowDefinition{});
  ASSERT_THAT(ui_view_, NotNull());

  auto* widget = static_cast<QWidget*>(ui_view_.get());
  auto* area = widget->findChild<QComboBox*>("eventAreaFilter");
  ASSERT_THAT(area, NotNull());
  EXPECT_THAT(widget->findChild<QListWidget*>(), IsNull())
      << "no areas sidebar beside the table";
}

// The filter bar's controls are wider than a journal tab may be, and their
// width once became the main window's minimum (1406 px with «Зона»). The bar
// must clip instead of widening the journal.
TEST_F(EventViewPanelSeverityTest, TheFilterBarDoesNotSetTheJournalsWidth) {
  view_ = std::make_unique<EventView>(env_.MakeControllerContext(),
                                      local_events_, /*is_panel=*/false);
  ui_view_ = view_->Init(WindowDefinition{});
  ASSERT_THAT(ui_view_, NotNull());

  auto* widget = static_cast<QWidget*>(ui_view_.get());
  auto* bar = widget->findChild<QWidget*>("eventFilterBar");
  ASSERT_THAT(bar, NotNull());
  EXPECT_LT(widget->minimumSizeHint().width(), bar->sizeHint().width());
}

namespace {

// Whether the journal lists every current alarm, which is when the shell keeps
// its own Events pane closed (backlog 1134).
class EventViewShowsCurrentAlarmsTest : public Test {
 protected:
  std::unique_ptr<EventView> MakeJournal(WindowDefinition definition,
                                         bool is_panel = false) {
    auto view = std::make_unique<EventView>(env_.MakeControllerContext(),
                                            local_events_, is_panel);
    ui_views_.emplace_back(view->Init(definition));
    return view;
  }

  static WindowDefinition CurrentMode() {
    WindowDefinition definition;
    definition.AddItem("mode", "Current");
    return definition;
  }

  AppEnvironment app_env_;
  ControllerEnvironment env_;
  LocalEvents local_events_;
  std::vector<std::unique_ptr<UiView>> ui_views_;
};

TEST_F(EventViewShowsCurrentAlarmsTest, OnlyAnUnfilteredCurrentJournalDoes) {
  EXPECT_TRUE(MakeJournal(CurrentMode())->ShowsCurrentAlarms());
  EXPECT_FALSE(MakeJournal(WindowDefinition{})->ShowsCurrentAlarms());
  EXPECT_FALSE(
      MakeJournal(CurrentMode(), /*is_panel=*/true)->ShowsCurrentAlarms());

  // A search hides the alarms it does not match.
  WindowDefinition searched = CurrentMode();
  searched.AddItem("Search").SetString("text", u"pump");
  EXPECT_FALSE(MakeJournal(searched)->ShowsCurrentAlarms());

  // So does a filter by object.
  WindowDefinition of_one_object = CurrentMode();
  of_one_object.AddItem("Item").SetString("path", "TS.1");
  EXPECT_FALSE(MakeJournal(of_one_object)->ShowsCurrentAlarms());
}

TEST_F(EventViewShowsCurrentAlarmsTest, AFilterChangeIsReportedToTheShell) {
  std::unique_ptr<EventView> journal = MakeJournal(CurrentMode());
  auto* unacknowledged_only = ui_views_.back()->findChild<QCheckBox*>(
      QStringLiteral("unacknowledgedOnly"));
  ASSERT_THAT(unacknowledged_only, NotNull());

  bool reported = true;
  EXPECT_CALL(env_.controller_delegate_, OnShowsCurrentAlarmsChanged())
      .Times(AtLeast(1))
      .WillRepeatedly([&] { reported = journal->ShowsCurrentAlarms(); });
  unacknowledged_only->click();

  EXPECT_FALSE(reported);
}

// The page saves its views on every switch, so a mode that is not saved is
// gone when the operator comes back to the Overview.
TEST_F(EventViewShowsCurrentAlarmsTest, TheCurrentModeSurvivesASavedPage) {
  WindowDefinition saved;
  MakeJournal(CurrentMode())->Save(saved);

  EXPECT_TRUE(MakeJournal(saved)->ShowsCurrentAlarms());
}

// Backlog 1119 (decided 2026-11-23): acknowledging in the journal is
// read-then-act. A double-click opens the row in the Inspector instead of
// acknowledging it, and «Квитировать все» asks a default-No question once it
// would acknowledge more than one event. The Client's own local events are
// used because they are always acknowledgeable, whatever the session's rights.
class EventViewAcknowledgeTest : public Test {
 protected:
  void CreateView() {
    view_ = std::make_unique<EventView>(env_.MakeControllerContext(),
                                        local_events_, /*is_panel=*/true);
    ui_view_ = view_->Init(WindowDefinition{});
    ASSERT_THAT(ui_view_, NotNull());
  }

  scada::aui::Table& table() {
    // The docked panel's view holds the table under its scope bar (no filter
    // bar or footer).
    // `Table` has no Q_OBJECT, so it is found through its QTableView base.
    auto* table = dynamic_cast<scada::aui::Table*>(
        static_cast<QWidget*>(ui_view_.get())->findChild<QTableView*>());
    scada::base::Check(table != nullptr, "the panel's view is not a table");
    return *table;
  }

  void Report(std::u16string_view message) {
    local_events_.ReportEvent(LocalEvents::SEV_ERROR,
                              scada::LocalizedText{std::u16string{message}});
  }

  void AcknowledgeAll() {
    CommandHandler* handler = view_->GetCommandHandler(ID_ACKNOWLEDGE_ALL);
    ASSERT_THAT(handler, NotNull());
    ASSERT_TRUE(handler->IsCommandEnabled(ID_ACKNOWLEDGE_ALL));
    handler->ExecuteCommand(ID_ACKNOWLEDGE_ALL);
    env_.executor_.Poll();
  }

  AppEnvironment app_env_;
  ControllerEnvironment env_;
  LocalEvents local_events_;

  std::unique_ptr<EventView> view_;
  std::unique_ptr<UiView> ui_view_;
};

Awaitable<MessageBoxResult> Answer(MessageBoxResult result) {
  co_return result;
}

}  // namespace

TEST_F(EventViewAcknowledgeTest,
       DoubleClickRevealsTheInspectorAndKeepsTheEvent) {
  Report(u"breaker tripped");
  CreateView();
  ASSERT_EQ(table().model()->rowCount(), 1);
  table().SelectRow(0);

  EXPECT_CALL(env_.controller_delegate_, RevealInspector()).Times(1);
  Q_EMIT table().doubleClicked(table().model()->index(0, 1));

  EXPECT_EQ(local_events_.events().size(), 1u);
}

TEST_F(EventViewAcknowledgeTest, AcknowledgeAllOfOneEventDoesNotAsk) {
  Report(u"breaker tripped");
  CreateView();

  EXPECT_CALL(env_.dialog_service_, RunMessageBox(_, _, _)).Times(0);
  AcknowledgeAll();

  EXPECT_TRUE(local_events_.events().empty());
}

TEST_F(EventViewAcknowledgeTest, AcknowledgeAllOfSeveralAsksAndNoKeepsThem) {
  Report(u"breaker tripped");
  Report(u"feeder lost");
  CreateView();

  // Default No: the platform's Return answers the question with No.
  std::u16string asked;
  EXPECT_CALL(env_.dialog_service_,
              RunMessageBox(_, _, MessageBoxMode::QuestionYesNoDefaultNo))
      .WillOnce([&asked](std::u16string_view message, std::u16string_view,
                         MessageBoxMode) {
        asked = message;
        return Answer(MessageBoxResult::No);
      });
  AcknowledgeAll();

  // The question names how many events Yes would acknowledge.
  EXPECT_NE(asked.find(u"2"), std::u16string::npos);

  EXPECT_EQ(local_events_.events().size(), 2u);
}

// Yes acknowledges the events the question counted, not one that arrived
// while it was open.
TEST_F(EventViewAcknowledgeTest,
       AcknowledgeAllYesAcknowledgesOnlyWhatItCounted) {
  Report(u"breaker tripped");
  Report(u"feeder lost");
  CreateView();

  EXPECT_CALL(env_.dialog_service_,
              RunMessageBox(_, _, MessageBoxMode::QuestionYesNoDefaultNo))
      .WillOnce(
          [this](std::u16string_view, std::u16string_view, MessageBoxMode) {
            Report(u"arrived while asking");
            return Answer(MessageBoxResult::Yes);
          });
  AcknowledgeAll();

  ASSERT_EQ(local_events_.events().size(), 1u);
  EXPECT_EQ(local_events_.events().front()->message,
            scada::LocalizedText{u"arrived while asking"});
}
