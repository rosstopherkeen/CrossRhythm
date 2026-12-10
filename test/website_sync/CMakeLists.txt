add_executable(WebsiteSyncTest
  WebsiteSyncTest.cpp
  ${REPO_ROOT}/src/network/WebsiteSyncMessage.cpp
  ${REPO_ROOT}/src/activities/reader/ReadingStatsUtils.cpp
)

# Reuse the Reading Rhythm host stubs (HalClock, CrossPointSettings, Logging).
target_include_directories(WebsiteSyncTest BEFORE PRIVATE
  ${REPO_ROOT}/test/reading_rhythm/stubs
)
target_include_directories(WebsiteSyncTest PRIVATE
  ${REPO_ROOT}/src
  ${REPO_ROOT}/src/network
  ${REPO_ROOT}/src/activities/reader
)

target_link_libraries(WebsiteSyncTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
  ArduinoJson
)

gtest_discover_tests(WebsiteSyncTest)
