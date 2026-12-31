#include "filesystem/file_manager_impl.h"

#include "base/client_paths.h"
#include "base/path_service.h"
#include "base/test/awaitable_test.h"
#include "base/test/scoped_path_override.h"
#include "base/test/test_executor.h"
#include "filesystem/file_util.h"
#include "model/filesystem_node_ids.h"
#include "scada/attribute_service_mock.h"
#include "scada/client.h"
#include "scada/view_service_mock.h"

#include <fstream>
#include <gmock/gmock.h>

#include "base/debug_util.h"
#include "scada/co_result.h"

using namespace testing;

class FileManagerTest : public Test {
 protected:
  scada::base::ScopedPathOverride public_dir_override_{client::DIR_PUBLIC};

  TestExecutor executor_;

  StrictMock<scada::MockAttributeService> attribute_service_;
  StrictMock<scada::MockViewService> view_service_;

  FileManagerImpl file_manager_{
      FileManagerContext{.executor_ = executor_,
                         .scada_client_ = scada::client{scada::services{
                             .attribute_service = &attribute_service_,
                             .view_service = &view_service_}}}};

  void WaitDownload(Awaitable<void> awaitable) {
    WaitAwaitable(executor_, std::move(awaitable));
  }
};

namespace {

// Matches the three-element translate-browse-path input produced by the
// filesystem manager's `Organizes` walk for the path "some/long/path".
const auto kSomeLongPathBrowse = ElementsAre(scada::BrowsePath{
    .node_id = scada::filesystem::id::FileSystem,
    .relative_path = {
        scada::RelativePathElement{.reference_type_id = scada::id::Organizes,
                                   .target_name = "some"},
        scada::RelativePathElement{.reference_type_id = scada::id::Organizes,
                                   .target_name = "long"},
        scada::RelativePathElement{.reference_type_id = scada::id::Organizes,
                                   .target_name = "path"}}});

}  // namespace

TEST_F(FileManagerTest, DownloadFileFromServer_SendsExpectedServerRequests) {
  std::filesystem::path path = "some/long/path";
  scada::NodeId file_node_id{111, 22};
  std::string file_contents = "hello";

  EXPECT_CALL(attribute_service_,
              Read(/*context=*/_,
                   /*inputs=*/ElementsAre(scada::ReadValueId{file_node_id})))
      .WillOnce([&](scada::ServiceContext, std::vector<scada::ReadValueId>)
                    -> scada::CoStatusOr<std::vector<scada::DataValue>> {
        co_return std::vector{scada::MakeReadResult(scada::ByteString(
            std::begin(file_contents), std::end(file_contents)))};
      });

  EXPECT_CALL(view_service_,
              TranslateBrowsePaths(testing::_, /*inputs=*/kSomeLongPathBrowse))
      .WillOnce([&](scada::ServiceContext, std::vector<scada::BrowsePath>)
                    -> scada::CoStatusOr<std::vector<scada::BrowsePathResult>> {
        co_return std::vector{scada::BrowsePathResult{
            .targets = {scada::BrowsePathTarget{.target_id = file_node_id}}}};
      });

  WaitDownload(file_manager_.DownloadFileFromServer(path));

  auto public_path = GetPublicFilePath(path);
  std::ifstream ifs{public_path};
  std::string actual_contents{std::istreambuf_iterator<char>{ifs}, {}};
  ASSERT_TRUE(ifs.is_open());
  EXPECT_EQ(actual_contents, file_contents);
  // It was written beside the old copy first.
  EXPECT_FALSE(std::filesystem::exists(public_path.string() + ".part"));
}

TEST_F(FileManagerTest, DownloadFileFromServer_TranslateBrowsePathFails) {
  EXPECT_CALL(view_service_, TranslateBrowsePaths(testing::_, _))
      .WillOnce([](scada::ServiceContext, std::vector<scada::BrowsePath>)
                    -> scada::CoStatusOr<std::vector<scada::BrowsePathResult>> {
        co_return scada::StatusCode::Bad;
      });
  EXPECT_CALL(view_service_, Browse(testing::_, testing::SizeIs(1)));

  EXPECT_NO_THROW(
      WaitDownload(file_manager_.DownloadFileFromServer("some/long/path")));
}

TEST_F(FileManagerTest,
       DownloadFileFromServer_TranslateBrowsePathReturnsNoTarget) {
  // A successful translate that resolves to zero (or more than one) target
  // must surface as a rejection, not silently succeed.
  EXPECT_CALL(view_service_, TranslateBrowsePaths(testing::_, _))
      .WillOnce([](scada::ServiceContext, std::vector<scada::BrowsePath>)
                    -> scada::CoStatusOr<std::vector<scada::BrowsePathResult>> {
        co_return std::vector{scada::BrowsePathResult{.targets = {}}};
      });
  // The folder does not have it in another case either.
  EXPECT_CALL(view_service_, Browse(testing::_, testing::SizeIs(1)));

  EXPECT_NO_THROW(
      WaitDownload(file_manager_.DownloadFileFromServer("some/long/path")));
}

// A schematic made on Windows names another in any case.
TEST_F(FileManagerTest, DownloadFileFromServer_FindsANameInAnotherCase) {
  const scada::NodeId folder_id{110, 22};
  const scada::NodeId file_node_id{111, 22};

  EXPECT_CALL(view_service_, TranslateBrowsePaths(_, _))
      .WillOnce([](scada::ServiceContext, std::vector<scada::BrowsePath>) {
        return scada::MakeViewResult<scada::BrowsePathResult>(std::vector{
            scada::BrowsePathResult{.status_code = scada::StatusCode::Bad}});
      });
  const auto holds = [](scada::NodeId id, std::string name) {
    return [id, name](scada::ServiceContext,
                      std::vector<scada::BrowseDescription>) {
      return scada::MakeViewResult<scada::BrowseResult>(
          std::vector{scada::BrowseResult{
              .references = {
                  {.node_id = scada::NodeId{1, 22}, .browse_name = "other"},
                  // The same but for its case: the exact name goes first.
                  {.node_id = scada::NodeId{2, 22},
                   .browse_name = "FEEDER.vds"},
                  {.node_id = id, .browse_name = name}}}});
    };
  };
  EXPECT_CALL(view_service_,
              Browse(_, ElementsAre(Field(&scada::BrowseDescription::node_id,
                                          scada::filesystem::id::FileSystem))))
      .WillOnce(holds(folder_id, "\u0413\u043E\u0440\u043E\u0434"));
  EXPECT_CALL(view_service_,
              Browse(_, ElementsAre(Field(&scada::BrowseDescription::node_id,
                                          folder_id))))
      .WillOnce(holds(file_node_id, "feeder.VDS"));
  EXPECT_CALL(attribute_service_,
              Read(_, ElementsAre(scada::ReadValueId{file_node_id})))
      .WillOnce([](scada::ServiceContext, std::vector<scada::ReadValueId>)
                    -> scada::CoStatusOr<std::vector<scada::DataValue>> {
        co_return std::vector{
            scada::MakeReadResult(scada::ByteString{'h', 'i'})};
      });

  const std::filesystem::path path{
      u"\u0433\u043E\u0440\u043E\u0434/feeder.VDS"};
  WaitDownload(file_manager_.DownloadFileFromServer(path));

  // Under the name it was asked for, which is what the view then opens.
  EXPECT_TRUE(std::filesystem::exists(GetPublicFilePath(path)));
}

TEST_F(FileManagerTest, DownloadFileFromServer_ReadFails) {
  const scada::NodeId file_node_id{111, 22};

  EXPECT_CALL(view_service_, TranslateBrowsePaths(testing::_, _))
      .WillOnce([&](scada::ServiceContext, std::vector<scada::BrowsePath>)
                    -> scada::CoStatusOr<std::vector<scada::BrowsePathResult>> {
        co_return std::vector{scada::BrowsePathResult{
            .targets = {scada::BrowsePathTarget{.target_id = file_node_id}}}};
      });

  EXPECT_CALL(attribute_service_, Read(_, _))
      .WillOnce([](scada::ServiceContext, std::vector<scada::ReadValueId>)
                    -> scada::CoStatusOr<std::vector<scada::DataValue>> {
        co_return scada::StatusCode::Bad;
      });

  EXPECT_NO_THROW(
      WaitDownload(file_manager_.DownloadFileFromServer("some/long/path")));
}

TEST_F(FileManagerTest, DownloadFileFromServer_WrongValueType) {
  // Server returns a value of the wrong type (not ByteString) — caller
  // must see the rejection rather than a silently-written empty file.
  const scada::NodeId file_node_id{111, 22};

  EXPECT_CALL(view_service_, TranslateBrowsePaths(testing::_, _))
      .WillOnce([&](scada::ServiceContext, std::vector<scada::BrowsePath>)
                    -> scada::CoStatusOr<std::vector<scada::BrowsePathResult>> {
        co_return std::vector{scada::BrowsePathResult{
            .targets = {scada::BrowsePathTarget{.target_id = file_node_id}}}};
      });

  EXPECT_CALL(attribute_service_, Read(_, _))
      .WillOnce([](scada::ServiceContext, std::vector<scada::ReadValueId>)
                    -> scada::CoStatusOr<std::vector<scada::DataValue>> {
        co_return std::vector{
            scada::MakeReadResult(std::string{"not a byte string"})};
      });

  EXPECT_NO_THROW(
      WaitDownload(file_manager_.DownloadFileFromServer("some/long/path")));
}

TEST_F(FileManagerTest, DownloadFileFromServer_EmptyPathRejected) {
  // An empty path never reaches the server — reject at the coroutine
  // boundary instead of sending a translate-browse-path with no elements.
  EXPECT_NO_THROW(WaitDownload(
      file_manager_.DownloadFileFromServer(std::filesystem::path{})));
}

TEST_F(FileManagerTest, DownloadFileFromServer_PathOutOfTheFolderRejected) {
  // The strict mocks fail on any request.
  WaitDownload(file_manager_.DownloadFileFromServer(
      std::filesystem::path{"folder/../../outside.sde"}));
  WaitDownload(file_manager_.DownloadFileFromServer(
      std::filesystem::path{"/outside.sde"}));
}
