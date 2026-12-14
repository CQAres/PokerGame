#include <gtest/gtest.h>
#include "net/channel.h"

namespace {
using namespace poker::net;

TEST(Frame, EverySplitAndCoalescedFrames) {
    Json value = {{"name", u8"玩家"}, {"text", std::string(260, 'x')}};
    auto frame = Encode(value);
    EXPECT_EQ(frame[0], 0);
    EXPECT_EQ(frame[1], 0);
    EXPECT_EQ(frame[2], 1);
    for (std::size_t i = 0; i < frame.size(); ++i) {
        Decoder decoder;
        EXPECT_TRUE(decoder.Feed(frame.substr(0, i)).empty());
        auto messages = decoder.Feed(frame.substr(i) + frame);
        ASSERT_EQ(messages.size(), 2u);
        EXPECT_EQ(messages[0], value);
        EXPECT_EQ(messages[1], value);
    }
}

TEST(Frame, BadLengthAndInvalidBody) {
    EXPECT_THROW(Decoder{}.Feed(std::string(4, 0)), std::length_error);
    EXPECT_THROW(Decoder{}.Feed(std::string(4, char(255))), std::length_error);
    EXPECT_THROW(Decoder{}.Feed(std::string(3, 0) + "\x02[]"), std::runtime_error);
    EXPECT_THROW(Decoder{}.Feed(std::string(3, 0) + "\x01{"), std::runtime_error);
    EXPECT_THROW(Encode(Json{{"x", std::string(MaxBody, 'x')}}), std::length_error);
}

TEST(Frame, ExactLimit) {
    Json value = {{"x", std::string(MaxBody - 8, 'x')}};
    auto bytes = Encode(value);
    ASSERT_EQ(bytes.size(), MaxBody + 4);
    EXPECT_EQ(Decoder{}.Feed(bytes).at(0), value);
}
} // namespace
