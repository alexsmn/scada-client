#include "services/operator_number.h"

#include <gtest/gtest.h>

namespace {

TEST(ParseOperatorNumberTest, AcceptsDecimalPointAndDecimalComma) {
  EXPECT_EQ(ParseOperatorNumber(u"12.5"), 12.5);
  EXPECT_EQ(ParseOperatorNumber(u"12,5"), 12.5);
  EXPECT_EQ(ParseOperatorNumber(u" -3,25 "), -3.25);
  EXPECT_EQ(ParseOperatorNumber(u"+7"), 7.0);
  EXPECT_EQ(ParseOperatorNumber(u"1e3"), 1000.0);
}

TEST(ParseOperatorNumberTest, RejectsWhatIsNotANumber) {
  EXPECT_EQ(ParseOperatorNumber(u""), std::nullopt);
  EXPECT_EQ(ParseOperatorNumber(u"12,5,1"), std::nullopt);
  EXPECT_EQ(ParseOperatorNumber(u"12 кВ"), std::nullopt);
  EXPECT_EQ(ParseOperatorNumber(u"abc"), std::nullopt);
}

}  // namespace
