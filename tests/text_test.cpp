#include <gtest/gtest.h>

#include <format>

#include "text.h"

using app::printable;

TEST(Text, KeepsPrintable)
{
    EXPECT_EQ(printable(""), "");
    EXPECT_EQ(printable("_ZN3std@@GLIBC_2.2.5 ~"), "_ZN3std@@GLIBC_2.2.5 ~");
    // Two, three and four bytes: a Go symbol, a word, an emoji.
    EXPECT_EQ(printable("main\u00b7f \u0444\u0443\u043d\u043a\u0446\u0456\u044f \u4e2d \U0001f600"),
              "main\u00b7f \u0444\u0443\u043d\u043a\u0446\u0456\u044f \u4e2d \U0001f600");
}

TEST(Text, EscapesControl)
{
    EXPECT_EQ(printable("a\x1b[31mb\n\x7f"), "a\\x1b[31mb\\x0a\\x7f");
    EXPECT_EQ(printable("back\\slash"), "back\\\\slash");
    // The control sequence introducer of 8-bit terminals.
    EXPECT_EQ(printable("\u009b"), "\\xc2\\x9b");
    // Characters that change the direction of the text, or are not seen.
    EXPECT_EQ(printable(std::string{'\xe2', '\x80', '\xae'}), "\\xe2\\x80\\xae");
    EXPECT_EQ(printable(std::string{'\xe2', '\x81', '\xa6'}), "\\xe2\\x81\\xa6");
    EXPECT_EQ(printable("\u200b"), "\\xe2\\x80\\x8b");
    EXPECT_EQ(printable("\u061c"), "\\xd8\\x9c");
    EXPECT_EQ(printable("\u00ad"), "\\xc2\\xad");
    EXPECT_EQ(printable("\ufeff"), "\\xef\\xbb\\xbf");
    EXPECT_EQ(printable("\ufff9"), "\\xef\\xbf\\xb9");
    EXPECT_EQ(printable("\U000e0041"), "\\xf3\\xa0\\x81\\x81");
}

TEST(Text, EscapesWrongUtf8)
{
    EXPECT_EQ(printable("\x80"), "\\x80");
    EXPECT_EQ(printable("\xff"), "\\xff");
    EXPECT_EQ(printable("\xc3"), "\\xc3");
    EXPECT_EQ(printable("\xc3(x"), "\\xc3(x");
    EXPECT_EQ(printable("\xe2\x82"), "\\xe2\\x82");
    // Longer than needed, a surrogate, and more than the highest code.
    EXPECT_EQ(printable("\xc0\xaf"), "\\xc0\\xaf");
    EXPECT_EQ(printable("\xe0\x80\xaf"), "\\xe0\\x80\\xaf");
    EXPECT_EQ(printable("\xed\xa0\x80"), "\\xed\\xa0\\x80");
    EXPECT_EQ(printable("\xf4\x90\x80\x80"), "\\xf4\\x90\\x80\\x80");
}

TEST(Text, Dump)
{
    EXPECT_EQ(app::dumpText(std::string_view("\x7f"
                                             "ELF\x02\0\x1b\x1f\n \xff",
                                             11)),
              "[DEL]ELF[STX].[ESC][US][LF] \xff\n");
    EXPECT_EQ(app::dumpText(""), "\n");
}
