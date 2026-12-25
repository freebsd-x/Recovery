#include "../src/flow.h"
#include <gtest/gtest.h>
using namespace recovery;

TEST(RecoveryFlow, DatesFromTheUpdatesNames) {
    EXPECT_EQ(dateOf("freebsdx-1.0.0.202612251106"), "2026-12-25 11:06");
    for (const char* no : {"default", "freebsdx-1.0.0", "freebsdx-1.0.0.20261225", "freebsdx-1.0.0.202613251106", "other-1.202612251106", "freebsdx-1.0.0.2026122511x6", ""})
        EXPECT_EQ(dateOf(no), "") << no;
}
TEST(RecoveryFlow, Endings) {
    Progress p{.state = Progress::State::Done};
    EXPECT_TRUE(thenRestart(What::Reinstall, p));
    EXPECT_FALSE(thenRestart(What::Check, p));
    EXPECT_STREQ(endTitle(What::Check, p), "The disk is fine");
    p.damage = true;
    EXPECT_STREQ(endTitle(What::Check, p), "The disk has damage");
    p.state = Progress::State::Failed;
    EXPECT_FALSE(thenRestart(What::Reinstall, p));
    EXPECT_STREQ(endTitle(What::GoBack, p), "That didn't work");
    EXPECT_FALSE(canStop(What::Password));
}
TEST(RecoveryFlow, Passwords) {
    EXPECT_STREQ(passwordWrong("correct horse", "correct horse"), "");
    EXPECT_STRNE(passwordWrong("short", "short"), "");
    EXPECT_STRNE(passwordWrong("correct horse", "correct hors"), "");
    EXPECT_STRNE(passwordWrong("", ""), "");
}
