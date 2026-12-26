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
TEST(RecoveryFlow, Copying) {
    EXPECT_EQ(sizeOf(15'518'924'800), "15.5 GB");
    EXPECT_EQ(sizeOf(256'060'514'304), "256 GB");
    EXPECT_EQ(sizeOf(512'000), "0.5 MB");
    EXPECT_EQ(roomOf("room:20000000000:4100000000"), (std::vector<std::string>{"20 GB", "4.1 GB"}));
    EXPECT_TRUE(roomOf("The stick is full").empty());
    EXPECT_TRUE(roomOf("room:1").empty());
    Progress p{.state = Progress::State::Done};
    EXPECT_STREQ(endTitle(What::Copy, p), "The files are copied");
    p.missed = 2;
    EXPECT_STREQ(endTitle(What::Copy, p), "Most files are copied");
    EXPECT_FALSE(thenRestart(What::Copy, p));
}
