/*
 * Copyright (c) 2026, RT-Thread Development Team
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Change Logs:
 * Date           Author       Notes
 * 2026-12-05     Dongly       the first version
 */

/**
 * Test Case Name: Ulog Output Path Test
 *
 * Test Objectives:
 *   Verify that the log lines of ulog_output(), ulog_output_ctx() and ulog_hexdump() reach a backend with the
 *   bytes, the byte count and the attributes the output path of components/utilities/ulog/ulog.c has to produce.
 *   Verify that ulog_output_ctx() without any calling context takes the path of ulog_output().
 *   Verify that a log line output while another line is being output does not recurse into the backends.
 *
 * Test Scenarios:
 *   Output log lines with ulog_output() with and without newline, with an empty format string, with an empty
 *   string argument and with an embedded NUL.
 *   Output log lines with ulog_output_ctx() with a calling context, with a long file name and without any context.
 *   Output log lines longer than the line buffer.
 *   Dump hex data with ulog_hexdump().
 *   Output a log line from the output callback of the test backend.
 *   Drop and keep log lines with the runtime filters.
 *
 * Verification Metrics:
 *   All uassert assertions pass without failure
 *   Every log line reaches the test backend with its expected text and byte count
 *   The color end sign is in front of the newline sign exactly when the level has a color
 *   A log line of ulog_output_ctx() without context equals the log line of ulog_output()
 *   A log line output while another line is being output never reaches the backends
 *   The log lines dropped by a runtime filter never reach the test backend
 *
 * Dependencies:
 *   Enable ulog (RT-Thread Components -> Utilities -> Enable ulog)
 *   Output Path Test (RT-Thread Utestcases -> Kernel Components -> Ulog Test -> Output Path Test)
 *   The runtime filters are verified only when they are enabled (Enable runtime log filter.)
 *
 * Expected Results:
 *   [  PASSED  ] [ result   ] testcase (components.utilities.ulog.output)
 */

#include <rtthread.h>
#include <ulog.h>
#include "utest.h"

#define UTEST_OUT_BACKEND_NAME "utest_out"       /**< name of the test backend */
#define UTEST_OUT_TAG_PREFIX   "ulog_"           /**< every tag of the log lines of the test starts with it */
#define UTEST_OUT_TAG          "ulog_out"        /**< tag of the log lines of the test */
#define UTEST_OUT_NESTED_TAG   "ulog_nst"        /**< tag of the nested log line */
#define UTEST_OUT_FILTER_TAG   "ulog_ftr"        /**< tag whose level filter is set by the filter test */
#define UTEST_OUT_NO_MATCH_TAG "no_such_tag"     /**< global filter tag which is not part of any tag of the test */
#define UTEST_OUT_MATCH_TAG    "log_ou"          /**< global filter tag which is part of the tag of the test */
#define UTEST_OUT_KEYWORD      "kwmark"          /**< keyword of the keyword filter */
#define UTEST_OUT_NESTED_BODY  "nested line END" /**< text of the nested log line */

#define UTEST_OUT_HIST_LINES 4    /**< log lines kept, the hex dump of the test outputs four lines */
#define UTEST_OUT_TAG_SIZE   32   /**< size of the tag copy of a log line */
#define UTEST_OUT_CTX_LINE   4242 /**< line number of the calling context of the test */
#define UTEST_OUT_TIMEOUT    10   /**< time limit of the test case, in seconds */

#define UTEST_OUT_STR_(x)  #x                /**< text of a macro value, do not use it directly */
#define UTEST_OUT_STR(x)   UTEST_OUT_STR_(x) /**< text of a macro value */
#define UTEST_OUT_CTX_FILE "ctx_file.c"      /**< file name of the calling context of the test */
#define UTEST_OUT_CTX_FUNC "ctx_func"        /**< function name of the calling context of the test */
/* the calling context prefix of ulog_output_ctx(): "[file:line func()] " */
#define UTEST_OUT_CTX(file, line, func) "[" file ":" UTEST_OUT_STR(line) " " func "()] "
/* the calling context of the test: the file name, the line number and the function name */
#define UTEST_OUT_CTX_TEST UTEST_OUT_CTX(UTEST_OUT_CTX_FILE, UTEST_OUT_CTX_LINE, UTEST_OUT_CTX_FUNC)

/* the colors ulog.c gives the levels, its own defaults are not visible outside of it; only RT_NULL or not matters */
#ifndef ULOG_COLOR_DEBUG
#define ULOG_COLOR_DEBUG RT_NULL
#endif
#ifndef ULOG_COLOR_INFO
#define ULOG_COLOR_INFO "32m"
#endif
#ifndef ULOG_COLOR_WARN
#define ULOG_COLOR_WARN "33m"
#endif
#ifndef ULOG_COLOR_ERROR
#define ULOG_COLOR_ERROR "31m"
#endif
#ifndef ULOG_COLOR_ASSERT
#define ULOG_COLOR_ASSERT "35m"
#endif
#ifdef ULOG_USING_COLOR
#define UTEST_OUT_CSI_END "\033[0m" /**< the color end sign, the same as CSI_END of ulog.c */
#else
#define UTEST_OUT_CSI_END "" /**< there is no color sign without the color output */
#endif

/* 300 bytes, longer than the line buffer */
static const char utest_out_long_text[] =
    "0123456789abcdefghij0123456789abcdefghij0123456789abcdefghij0123456789abcdefghij0123456789abcdefghij"
    "0123456789abcdefghij0123456789abcdefghij0123456789abcdefghij0123456789abcdefghij0123456789abcdefghij"
    "0123456789abcdefghij0123456789abcdefghij0123456789abcdefghij0123456789abcdefghij0123456789abcdefghij";

/* 196 bytes, only its file name part is output in the calling context */
static const char utest_out_long_file[] =
    "/dir0_00000000000000000000000000000000"
    "/dir1_11111111111111111111111111111111"
    "/dir2_22222222222222222222222222222222"
    "/dir3_33333333333333333333333333333333"
    "/dir4_4444444444444444444444444444444"
    "/base.c";

/* 32 bytes, dumped with a width of 8 bytes */
static const rt_uint8_t utest_out_hex_data[32] = {
    'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H',
    'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P',
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
    0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f
};

/* the text of the four hex dump lines: every byte followed by a space, a space after the eighth byte, two
 * more spaces, then the printable byte or a dot */
static const char * const utest_out_hex_text[UTEST_OUT_HIST_LINES] = {
    "0000-0008: 41 42 43 44 45 46 47 48    ABCDEFGH" ULOG_NEWLINE_SIGN,
    "0008-0010: 49 4A 4B 4C 4D 4E 4F 50    IJKLMNOP" ULOG_NEWLINE_SIGN,
    "0010-0018: 00 01 02 03 04 05 06 07    ........" ULOG_NEWLINE_SIGN,
    "0018-0020: 08 09 0A 0B 0C 0D 0E 0F    ........" ULOG_NEWLINE_SIGN
};

enum
{
    UTEST_OUT_NESTED_IDLE = 0, /* no nested output is armed */
    UTEST_OUT_NESTED_ARMED,    /* the next callback outputs a nested log line */
    UTEST_OUT_NESTED_RUNNING,  /* the nested log line is being output */
};

/* a log line received by the test backend */
struct utest_out_line
{
    rt_uint32_t seq;                  /* number of the log line since the records were cleared */
    rt_uint32_t level;                /* level of the log line */
    rt_bool_t is_raw;                 /* RT_TRUE when the log line is a raw text */
    rt_size_t len;                    /* byte count of the log line */
    char tag[UTEST_OUT_TAG_SIZE];     /* tag of the log line */
    char log[ULOG_LINE_BUF_SIZE + 1]; /* bytes of the log line, terminated for the string functions */
};

#ifdef ULOG_USING_FILTER
/* the tags whose level filters are reset while the test runs */
static const char * const utest_out_filter_tags[] =
{
    UTEST_OUT_TAG,
    UTEST_OUT_NESTED_TAG,
    UTEST_OUT_FILTER_TAG,
};
#define UTEST_OUT_FILTER_TAGS_NUM (sizeof(utest_out_filter_tags) / sizeof(utest_out_filter_tags[0]))

/* the filter settings used before the test, they are restored when the test is done */
struct utest_out_filter
{
    rt_uint32_t level;                                   /* global filter level */
    rt_uint32_t tag_level[UTEST_OUT_FILTER_TAGS_NUM];    /* level filter of every tag of the test */
    char tag[ULOG_FILTER_TAG_MAX_LEN + 1];               /* global filter tag */
    char keyword[ULOG_FILTER_KW_MAX_LEN + 1];            /* global filter keyword */
};
#endif /* ULOG_USING_FILTER */

static struct ulog_backend utest_backend;
static struct utest_out_line utest_lines[UTEST_OUT_HIST_LINES]; /* the last log lines received */
static rt_uint32_t utest_lines_index;                           /* slot of the next log line */
static rt_uint32_t utest_calls;                                 /* log lines received since the records were cleared */
static rt_uint32_t utest_nested_hits;                           /* nested log lines which reached the backend */
static RT_DEFINE_SPINLOCK(utest_lock);
static volatile rt_uint32_t utest_nested_state;
static volatile rt_bool_t utest_nested_ctx; /* RT_TRUE when the nested log line is output with ulog_output_ctx() */
static rt_bool_t utest_backend_registered;
static ulog_backend_t utest_console_backend;
static ulog_backend_filter_t utest_console_filter_old;
#ifdef ULOG_USING_FILTER
static struct utest_out_filter utest_filter_saved;
#endif /* ULOG_USING_FILTER */

/* Check whether a tag belongs to the log lines of the test. */
static rt_bool_t utest_out_tag_is_test(const char *tag)
{
    return (rt_bool_t)((tag != RT_NULL) &&
                       (rt_strncmp(tag, UTEST_OUT_TAG_PREFIX, sizeof(UTEST_OUT_TAG_PREFIX) - 1) == 0));
}

/* Count of the log lines received since the records were cleared. */
static rt_uint32_t utest_out_calls_get(void)
{
    rt_base_t level;
    rt_uint32_t calls;

    level = rt_spin_lock_irqsave(&utest_lock);
    calls = utest_calls;
    rt_spin_unlock_irqrestore(&utest_lock, level);

    return calls;
}

/* Count of the nested log lines which reached the backend. */
static rt_uint32_t utest_out_nested_hits_get(void)
{
    rt_base_t level;
    rt_uint32_t hits;

    level = rt_spin_lock_irqsave(&utest_lock);
    hits = utest_nested_hits;
    rt_spin_unlock_irqrestore(&utest_lock, level);

    return hits;
}

/* Clear the kept log lines and the counters. */
static void utest_out_clear(void)
{
    rt_base_t level;

    level = rt_spin_lock_irqsave(&utest_lock);
    rt_memset(utest_lines, 0, sizeof(utest_lines));
    utest_lines_index = 0;
    utest_calls = 0;
    utest_nested_hits = 0;
    utest_nested_state = UTEST_OUT_NESTED_IDLE;
    rt_spin_unlock_irqrestore(&utest_lock, level);
}

/*
 * Find the text following the log head of a log line, the log head always ends with ": ".
 * The log head holds the run time, so its byte count is not known by the test.
 *
 * @return RT_NULL when the log head is not found
 */
static const char *utest_out_text_find(const struct utest_out_line *line)
{
    const char *head_end = rt_strstr(line->log, ": ");

    return (head_end == RT_NULL) ? RT_NULL : head_end + 2;
}

/* Check whether the log line ends with the given text. */
static rt_bool_t utest_out_ends_with(const struct utest_out_line *line, const char *text)
{
    rt_size_t text_len = rt_strlen(text);

    return (rt_bool_t)((line->len <= ULOG_LINE_BUF_SIZE) && (line->len >= text_len) &&
                       (rt_memcmp(line->log + line->len - text_len, text, text_len) == 0));
}

/* Check whether ulog gives the level a color, see color_output_info[] in ulog.c. */
static rt_bool_t utest_out_level_has_color(rt_uint32_t level)
{
    const char *color = RT_NULL;

#ifdef ULOG_USING_COLOR
    switch (level)
    {
    case LOG_LVL_ASSERT:
        color = ULOG_COLOR_ASSERT;
        break;
    case LOG_LVL_ERROR:
        color = ULOG_COLOR_ERROR;
        break;
    case LOG_LVL_WARNING:
        color = ULOG_COLOR_WARN;
        break;
    case LOG_LVL_INFO:
        color = ULOG_COLOR_INFO;
        break;
    case LOG_LVL_DBG:
        color = ULOG_COLOR_DEBUG;
        break;
    default:
        break;
    }
#else
    RT_UNUSED(level);
#endif /* ULOG_USING_COLOR */

    return (rt_bool_t)(color != RT_NULL);
}

/* Byte count of the color end sign of a log line of the level, it is 0 when the level has no color. */
static rt_size_t utest_out_color_end_len(rt_uint32_t level)
{
    return (utest_out_level_has_color(level) != RT_FALSE) ? (sizeof(UTEST_OUT_CSI_END) - 1) : 0;
}

/*
 * Take the color end sign off the log line, ulog puts it in front of the newline sign
 * when the level has a color. The text of the log line can be compared with plain strings afterwards.
 */
static void utest_out_line_uncolor(struct utest_out_line *line)
{
#ifdef ULOG_USING_COLOR
    const rt_size_t end_len = rt_strlen(UTEST_OUT_CSI_END);
    const rt_size_t newline_len = rt_strlen(ULOG_NEWLINE_SIGN);
    rt_bool_t has_end = RT_FALSE;

    if (utest_out_ends_with(line, UTEST_OUT_CSI_END ULOG_NEWLINE_SIGN) != RT_FALSE)
    {
        /* the newline sign moves in front of the color end sign */
        rt_memmove(line->log + line->len - end_len - newline_len,
                   line->log + line->len - newline_len, newline_len);
        line->len -= end_len;
        line->log[line->len] = '\0';
        has_end = RT_TRUE;
    }
    else if (utest_out_ends_with(line, UTEST_OUT_CSI_END) != RT_FALSE)
    {
        line->len -= end_len;
        line->log[line->len] = '\0';
        has_end = RT_TRUE;
    }

    /* the color end sign is there exactly when the level has a color */
    uassert_true(has_end == utest_out_level_has_color(line->level));
#else
    RT_UNUSED(line);
#endif /* ULOG_USING_COLOR */
}

/*
 * Copy the log line received back lines before the last one, back is 0 for the last one
 * and must be smaller than UTEST_OUT_HIST_LINES. The color end sign of the log line is taken off.
 *
 * @return RT_TRUE when the log line was received
 */
static rt_bool_t utest_out_line_get(struct utest_out_line *line, rt_uint32_t back)
{
    rt_base_t level;
    rt_bool_t got;

    level = rt_spin_lock_irqsave(&utest_lock);
    got = (rt_bool_t)(utest_calls > back);
    if (got != RT_FALSE)
    {
        rt_uint32_t index = (utest_lines_index + UTEST_OUT_HIST_LINES - 1 - back) % UTEST_OUT_HIST_LINES;

        rt_memcpy(line, &utest_lines[index], sizeof(*line));
    }
    rt_spin_unlock_irqrestore(&utest_lock, level);

    if (got != RT_FALSE)
    {
        utest_out_line_uncolor(line);
    }

    return got;
}

/* Drop the log lines of the test on the console backend, the utest framework reports through it. */
static rt_bool_t utest_out_console_filter(struct ulog_backend *backend, rt_uint32_t level, const char *tag,
                                          rt_bool_t is_raw, const char *log, rt_size_t len)
{
    return (rt_bool_t)(utest_out_tag_is_test(tag) == RT_FALSE);
}

/* Output callback of the test backend, it keeps the log lines of the test. */
static void utest_out_backend_output(struct ulog_backend *backend, rt_uint32_t level, const char *tag,
                                     rt_bool_t is_raw, const char *log, rt_size_t len)
{
    struct utest_out_line *line;
    rt_base_t irq_level;
    rt_size_t copy_len;

    RT_UNUSED(backend);

    /* the log lines of the utest framework and of the other log sources are not verified */
    if (utest_out_tag_is_test(tag) == RT_FALSE)
    {
        return;
    }

    /* output a nested log line while the current log line is being output */
    if (utest_nested_state == UTEST_OUT_NESTED_ARMED)
    {
        utest_nested_state = UTEST_OUT_NESTED_RUNNING;
        if (utest_nested_ctx == RT_FALSE)
        {
            ulog_output(LOG_LVL_ERROR, UTEST_OUT_NESTED_TAG, RT_TRUE, "%s", UTEST_OUT_NESTED_BODY);
        }
        else
        {
            ulog_output_ctx(LOG_LVL_ERROR, UTEST_OUT_NESTED_TAG, "nested.c", "nested_func", 3, RT_TRUE,
                            "%s", UTEST_OUT_NESTED_BODY);
        }
        utest_nested_state = UTEST_OUT_NESTED_IDLE;
    }
    else if (utest_nested_state == UTEST_OUT_NESTED_RUNNING)
    {
        /* the nested log line reached the backend, stop it from recursing deeper */
        irq_level = rt_spin_lock_irqsave(&utest_lock);
        utest_nested_hits++;
        rt_spin_unlock_irqrestore(&utest_lock, irq_level);
        utest_nested_state = UTEST_OUT_NESTED_IDLE;
    }

    irq_level = rt_spin_lock_irqsave(&utest_lock);
    line = &utest_lines[utest_lines_index];
    utest_lines_index = (utest_lines_index + 1) % UTEST_OUT_HIST_LINES;
    line->seq = ++utest_calls;
    line->level = level;
    line->is_raw = is_raw;
    line->len = len;

    /* the log line is not terminated, the bytes are copied and a terminator is added for the string functions */
    copy_len = (len < ULOG_LINE_BUF_SIZE) ? len : ULOG_LINE_BUF_SIZE;
    if ((log != RT_NULL) && (copy_len > 0))
    {
        rt_memcpy(line->log, log, copy_len);
    }
    line->log[copy_len] = '\0';

    if (tag != RT_NULL)
    {
        rt_strncpy(line->tag, tag, sizeof(line->tag) - 1);
        line->tag[sizeof(line->tag) - 1] = '\0';
    }
    else
    {
        line->tag[0] = '\0';
    }
    rt_spin_unlock_irqrestore(&utest_lock, irq_level);
}

/* Check whether a character is a digit. */
static rt_bool_t utest_out_is_digit(char ch)
{
    return (rt_bool_t)(((unsigned int)((unsigned char)ch - '0')) < 10u);
}

/*
 * Compare two log heads, the digits are left out: they hold the run time,
 * which may advance between two outputs.
 */
static rt_bool_t utest_out_head_same(const char *first, const char *first_end,
                                     const char *second, const char *second_end)
{
    while ((first < first_end) && (second < second_end))
    {
        if (utest_out_is_digit(*first) != RT_FALSE)
        {
            first++;
        }
        else if (utest_out_is_digit(*second) != RT_FALSE)
        {
            second++;
        }
        else if (*first != *second)
        {
            return RT_FALSE;
        }
        else
        {
            first++;
            second++;
        }
    }

    /* the digits of the longer log head are left out as well */
    while ((first < first_end) && (utest_out_is_digit(*first) != RT_FALSE))
    {
        first++;
    }
    while ((second < second_end) && (utest_out_is_digit(*second) != RT_FALSE))
    {
        second++;
    }

    return (rt_bool_t)((first == first_end) && (second == second_end));
}

/*
 * Compare two log lines byte by byte, the digits of the log heads are left out: the run time may
 * advance between the two outputs, so the log heads may differ in their digits only.
 * The bytes following the log heads have to be the same, and their byte count as well.
 */
static rt_bool_t utest_out_line_same(const struct utest_out_line *first, const struct utest_out_line *second)
{
    const char *first_text = utest_out_text_find(first);
    const char *second_text = utest_out_text_find(second);
    rt_size_t first_len;
    rt_size_t second_len;

    if ((first_text == RT_NULL) || (second_text == RT_NULL))
    {
        return RT_FALSE;
    }

    first_len = first->len - (rt_size_t)(first_text - first->log);
    second_len = second->len - (rt_size_t)(second_text - second->log);
    if ((first_len != second_len) || (first_len > ULOG_LINE_BUF_SIZE))
    {
        return RT_FALSE;
    }
    if ((first_len > 0) && (rt_memcmp(first_text, second_text, first_len) != 0))
    {
        return RT_FALSE;
    }

    return utest_out_head_same(first->log, first_text, second->log, second_text);
}

/* Verify the level and the tag of a log line, and that it is not a raw text. */
static void utest_out_line_verify(const struct utest_out_line *line, rt_uint32_t level, const char *tag)
{
    uassert_int_equal(line->level, level);
    uassert_str_equal(line->tag, tag);
    uassert_true(line->is_raw == RT_FALSE);
}

/*
 * Take the log line received last and verify it.
 *
 * @return RT_FALSE when no log line was received
 */
static rt_bool_t utest_out_line_take(struct utest_out_line *line, rt_uint32_t level, const char *tag)
{
    rt_bool_t got;

    got = utest_out_line_get(line, 0);
    uassert_true(got != RT_FALSE);
    if (got == RT_FALSE)
    {
        return RT_FALSE;
    }
    utest_out_line_verify(line, level, tag);

    return RT_TRUE;
}

/* Verify the text following the log head of the log line, and that its byte count is its string length. */
static void utest_out_text_verify(const struct utest_out_line *line, const char *text)
{
    const char *found = utest_out_text_find(line);

    uassert_not_null(found);
    if (found == RT_NULL)
    {
        return;
    }

    uassert_str_equal(found, text);
    uassert_true(line->len == rt_strlen(line->log));
}

/* Verify a log line of ulog_output() reaches the backend with its level, its tag and its text. */
static void ulog_output_plain_test(void)
{
    struct utest_out_line line;

    utest_out_clear();

    ulog_output(LOG_LVL_WARNING, UTEST_OUT_TAG, RT_TRUE, "plain %d %s", 7, "x");

    uassert_int_equal(utest_out_calls_get(), 1);
    if (utest_out_line_take(&line, LOG_LVL_WARNING, UTEST_OUT_TAG) == RT_FALSE)
    {
        return;
    }
    utest_out_text_verify(&line, "plain 7 x" ULOG_NEWLINE_SIGN);

    /* the text is the same without the newline, the newline sign is left out */
    ulog_output(LOG_LVL_WARNING, UTEST_OUT_TAG, RT_FALSE, "plain %d %s", 7, "x");

    uassert_int_equal(utest_out_calls_get(), 2);
    if (utest_out_line_take(&line, LOG_LVL_WARNING, UTEST_OUT_TAG) == RT_FALSE)
    {
        return;
    }
    utest_out_text_verify(&line, "plain 7 x");
    uassert_false(utest_out_ends_with(&line, ULOG_NEWLINE_SIGN) != RT_FALSE);
}

/* Verify a log line of ulog_output_ctx() reaches the backend with its calling context. */
static void ulog_output_ctx_test(void)
{
    struct utest_out_line ctx_line;
    struct utest_out_line out_line;
    const char *ctx_text;
    const char *out_text;
    rt_bool_t ctx_got;
    rt_bool_t out_got;

    /* the long file name of the test has the size its comment tells */
    uassert_int_equal(sizeof(utest_out_long_file) - 1, 196);

    utest_out_clear();

    /* the file name is the last component of the path */
    ulog_output_ctx(LOG_LVL_INFO, UTEST_OUT_TAG, "/home/rt-thread/components/" UTEST_OUT_CTX_FILE,
                    UTEST_OUT_CTX_FUNC, UTEST_OUT_CTX_LINE, RT_TRUE, "ctx body %d", 5);

    uassert_int_equal(utest_out_calls_get(), 1);
    if (utest_out_line_take(&ctx_line, LOG_LVL_INFO, UTEST_OUT_TAG) == RT_FALSE)
    {
        return;
    }
    utest_out_text_verify(&ctx_line, UTEST_OUT_CTX_TEST "ctx body 5" ULOG_NEWLINE_SIGN);

    /* a long file name: the directories are left out, the log line stays in the line buffer */
    ulog_output_ctx(LOG_LVL_INFO, UTEST_OUT_TAG, utest_out_long_file, UTEST_OUT_CTX_FUNC,
                    UTEST_OUT_CTX_LINE, RT_TRUE, "long file %d", 1);

    uassert_int_equal(utest_out_calls_get(), 2);
    if (utest_out_line_take(&ctx_line, LOG_LVL_INFO, UTEST_OUT_TAG) == RT_FALSE)
    {
        return;
    }
    utest_out_text_verify(&ctx_line,
                          UTEST_OUT_CTX("base.c", UTEST_OUT_CTX_LINE, UTEST_OUT_CTX_FUNC) "long file 1" ULOG_NEWLINE_SIGN);
    uassert_true(ctx_line.len <= ULOG_LINE_BUF_SIZE);
    uassert_null(rt_strstr(ctx_line.log, "/dir0"));

    /* the log line of ulog_output() differs in the context prefix only */
    utest_out_clear();
    ulog_output_ctx(LOG_LVL_INFO, UTEST_OUT_TAG, "/home/rt-thread/components/" UTEST_OUT_CTX_FILE,
                    UTEST_OUT_CTX_FUNC, UTEST_OUT_CTX_LINE, RT_TRUE, "ctx body %d", 5);
    ulog_output(LOG_LVL_INFO, UTEST_OUT_TAG, RT_TRUE, "ctx body %d", 5);

    uassert_int_equal(utest_out_calls_get(), 2);
    ctx_got = utest_out_line_get(&ctx_line, 1);
    out_got = utest_out_line_get(&out_line, 0);
    uassert_true((ctx_got != RT_FALSE) && (out_got != RT_FALSE));
    if ((ctx_got == RT_FALSE) || (out_got == RT_FALSE))
    {
        return;
    }
    utest_out_line_verify(&ctx_line, LOG_LVL_INFO, UTEST_OUT_TAG);
    utest_out_line_verify(&out_line, LOG_LVL_INFO, UTEST_OUT_TAG);
    ctx_text = utest_out_text_find(&ctx_line);
    out_text = utest_out_text_find(&out_line);
    uassert_not_null(ctx_text);
    uassert_not_null(out_text);
    if ((ctx_text == RT_NULL) || (out_text == RT_NULL))
    {
        return;
    }

    /* the context prefix has to be inside the log line before the rest of the line is compared */
    if (((rt_size_t)(ctx_text - ctx_line.log) + (sizeof(UTEST_OUT_CTX_TEST) - 1)) <= ctx_line.len)
    {
        uassert_str_equal(ctx_text + (sizeof(UTEST_OUT_CTX_TEST) - 1), out_text);
    }
    else
    {
        uassert_true(RT_FALSE);
    }
}

/*
 * Output a text with ulog_output_ctx() without any context and with ulog_output(),
 * verify the two log lines are the same.
 *
 * @param ctx_line_no is the line number given to ulog_output_ctx().
 * @param newline is passed to both outputs.
 * @param text is the text of the log lines.
 */
static void utest_out_same_check(rt_int32_t ctx_line_no, rt_bool_t newline, const char *text)
{
    struct utest_out_line ctx_line;
    struct utest_out_line out_line;
    rt_bool_t ctx_got;
    rt_bool_t out_got;

    utest_out_clear();

    ulog_output_ctx(LOG_LVL_INFO, UTEST_OUT_TAG, RT_NULL, RT_NULL, ctx_line_no, newline, "%s", text);
    ulog_output(LOG_LVL_INFO, UTEST_OUT_TAG, newline, "%s", text);

    ctx_got = utest_out_line_get(&ctx_line, 1);
    out_got = utest_out_line_get(&out_line, 0);
    uassert_true((ctx_got != RT_FALSE) && (out_got != RT_FALSE));
    if ((ctx_got == RT_FALSE) || (out_got == RT_FALSE))
    {
        return;
    }

    uassert_int_equal(utest_out_calls_get(), 2);
    utest_out_line_verify(&ctx_line, LOG_LVL_INFO, UTEST_OUT_TAG);
    utest_out_line_verify(&out_line, LOG_LVL_INFO, UTEST_OUT_TAG);
    uassert_true(utest_out_line_same(&ctx_line, &out_line) != RT_FALSE);
    uassert_true(ctx_line.len == rt_strlen(ctx_line.log));
    uassert_true(out_line.len == rt_strlen(out_line.log));
}

/* Verify ulog_output_ctx() without any context gives the same log line as ulog_output(). */
static void ulog_output_no_ctx_test(void)
{
    static const rt_int32_t no_lines[] = { 0, -1 };
    rt_size_t i;

    for (i = 0; i < (sizeof(no_lines) / sizeof(no_lines[0])); i++)
    {
        utest_out_same_check(no_lines[i], RT_TRUE, "no context 7 text");
        utest_out_same_check(no_lines[i], RT_FALSE, "no context 7 text");
        utest_out_same_check(no_lines[i], RT_TRUE, utest_out_long_text);
    }
}

/* Verify a text longer than the line buffer is cut, and the kept part is the start of the text. */
static void ulog_output_long_test(void)
{
    struct utest_out_line line;
    const char *found;
    rt_size_t text_len;

    /* the long text of the test has the size its comment tells */
    uassert_int_equal(sizeof(utest_out_long_text) - 1, 300);

    utest_out_clear();

    ulog_output(LOG_LVL_WARNING, UTEST_OUT_TAG, RT_TRUE, "%s", utest_out_long_text);

    uassert_int_equal(utest_out_calls_get(), 1);
    if (utest_out_line_take(&line, LOG_LVL_WARNING, UTEST_OUT_TAG) == RT_FALSE)
    {
        return;
    }
    uassert_true(line.len <= ULOG_LINE_BUF_SIZE);
    uassert_true(line.len == rt_strlen(line.log));
    uassert_true(utest_out_ends_with(&line, ULOG_NEWLINE_SIGN) != RT_FALSE);

    found = utest_out_text_find(&line);
    uassert_not_null(found);
    if (found == RT_NULL)
    {
        return;
    }

    /* every byte between the log head and the newline sign is the start of the long text */
    text_len = line.len - (rt_size_t)(found - line.log) - rt_strlen(ULOG_NEWLINE_SIGN);
    uassert_true(text_len > 0);
    if ((text_len > 0) && (text_len < (sizeof(utest_out_long_text) - 1)))
    {
        uassert_true(rt_memcmp(found, utest_out_long_text, text_len) == 0);

        /* the cut log line fills the line buffer, room is left for the string end sign and for the color end sign */
        uassert_int_equal(line.len + utest_out_color_end_len(LOG_LVL_WARNING) + sizeof((char)'\0'),
                          ULOG_LINE_BUF_SIZE);
    }
}

/* Verify a string with an embedded NUL is output up to the NUL only. */
static void ulog_output_nul_test(void)
{
    static const char with_nul[] = "a\0b"; /* a string holding an embedded NUL, 3 characters */
    struct utest_out_line line;
    const char *found;
    rt_size_t text_len;

    utest_out_clear();

    ulog_output(LOG_LVL_WARNING, UTEST_OUT_TAG, RT_TRUE, "%s", with_nul);

    uassert_int_equal(utest_out_calls_get(), 1);
    if (utest_out_line_take(&line, LOG_LVL_WARNING, UTEST_OUT_TAG) == RT_FALSE)
    {
        return;
    }
    utest_out_text_verify(&line, "a" ULOG_NEWLINE_SIGN);

    /* a NUL made by the format does not end the log line: the byte count covers the bytes after the NUL as well */
    ulog_output(LOG_LVL_WARNING, UTEST_OUT_TAG, RT_TRUE, "a%cb", '\0');

    uassert_int_equal(utest_out_calls_get(), 2);
    if (utest_out_line_take(&line, LOG_LVL_WARNING, UTEST_OUT_TAG) == RT_FALSE)
    {
        return;
    }
    found = utest_out_text_find(&line);
    uassert_not_null(found);
    if (found == RT_NULL)
    {
        return;
    }
    text_len = line.len - (rt_size_t)(found - line.log);
    uassert_int_equal(text_len, sizeof(with_nul) - 1 + rt_strlen(ULOG_NEWLINE_SIGN));
    if (text_len == (sizeof(with_nul) - 1 + rt_strlen(ULOG_NEWLINE_SIGN)))
    {
        uassert_true(rt_memcmp(found, with_nul, sizeof(with_nul) - 1) == 0);
        uassert_true(utest_out_ends_with(&line, ULOG_NEWLINE_SIGN) != RT_FALSE);
    }

    /* the string ends at the NUL, one character after the log head */
    uassert_int_equal(rt_strlen(line.log), (rt_size_t)(found - line.log) + 1);
}

/*
 * Output a log line whose output calls a nested log line from the output callback of the test backend,
 * verify the nested log line does not reach the backend.
 */
static void utest_out_nested_check(void)
{
    struct utest_out_line line;

    utest_out_clear();
    utest_nested_state = UTEST_OUT_NESTED_ARMED;

    ulog_output(LOG_LVL_WARNING, UTEST_OUT_TAG, RT_TRUE, "outer %d", 1);

    /* the nested log line was output, only the outer log line reached the backend */
    uassert_int_equal(utest_nested_state, UTEST_OUT_NESTED_IDLE);
    uassert_int_equal(utest_out_nested_hits_get(), 0);
    uassert_int_equal(utest_out_calls_get(), 1);
    if (utest_out_line_take(&line, LOG_LVL_WARNING, UTEST_OUT_TAG) == RT_FALSE)
    {
        return;
    }
    utest_out_text_verify(&line, "outer 1" ULOG_NEWLINE_SIGN);
}

/* Verify a log line output while another line is being output does not reach the backends. */
static void ulog_output_nested_test(void)
{
    /* the nested log line is output with ulog_output() */
    utest_nested_ctx = RT_FALSE;
    utest_out_nested_check();

    /* the nested log line is output with ulog_output_ctx(), which shares the recursion guard */
    utest_nested_ctx = RT_TRUE;
    utest_out_nested_check();
}

/* Verify a log line with an empty format string, or with an empty string, holds its log head only. */
static void ulog_output_empty_test(void)
{
    struct utest_out_line line;

    utest_out_clear();

    ulog_output(LOG_LVL_WARNING, UTEST_OUT_TAG, RT_TRUE, "");

    uassert_int_equal(utest_out_calls_get(), 1);
    if (utest_out_line_take(&line, LOG_LVL_WARNING, UTEST_OUT_TAG) == RT_FALSE)
    {
        return;
    }
    utest_out_text_verify(&line, ULOG_NEWLINE_SIGN);

    ulog_output(LOG_LVL_WARNING, UTEST_OUT_TAG, RT_FALSE, "");

    uassert_int_equal(utest_out_calls_get(), 2);
    if (utest_out_line_take(&line, LOG_LVL_WARNING, UTEST_OUT_TAG) == RT_FALSE)
    {
        return;
    }
    utest_out_text_verify(&line, "");

    ulog_output(LOG_LVL_WARNING, UTEST_OUT_TAG, RT_TRUE, "%s", "");

    uassert_int_equal(utest_out_calls_get(), 3);
    if (utest_out_line_take(&line, LOG_LVL_WARNING, UTEST_OUT_TAG) == RT_FALSE)
    {
        return;
    }
    utest_out_text_verify(&line, ULOG_NEWLINE_SIGN);
}

/* Verify the lines of a hex dump reach the backend through the same output path as the log lines. */
static void ulog_output_hex_test(void)
{
    struct utest_out_line line;
    rt_size_t i;

    utest_out_clear();

    ulog_hexdump(UTEST_OUT_TAG, 8, utest_out_hex_data, sizeof(utest_out_hex_data));

    uassert_int_equal(utest_out_calls_get(), UTEST_OUT_HIST_LINES);
    for (i = 0; i < UTEST_OUT_HIST_LINES; i++)
    {
        /* the oldest line first */
        if (utest_out_line_get(&line, (rt_uint32_t)(UTEST_OUT_HIST_LINES - 1 - i)) == RT_FALSE)
        {
            return;
        }
        uassert_int_equal(line.seq, i + 1);
        utest_out_line_verify(&line, LOG_LVL_DBG, UTEST_OUT_TAG);
        utest_out_text_verify(&line, utest_out_hex_text[i]);
    }
}

#ifdef ULOG_USING_FILTER
/*
 * Save the filter settings used before the test, and reset the filters to the baseline of the test:
 * every log line of the test passes them, so a filter set by the earlier log sources can not drop a log
 * line the test expects.
 */
static void utest_out_filter_baseline_set(void)
{
    rt_size_t i;

    ulog_global_filter_lvl_set(LOG_FILTER_LVL_ALL);
    ulog_global_filter_tag_set("");
    ulog_global_filter_kw_set("");
    for (i = 0; i < UTEST_OUT_FILTER_TAGS_NUM; i++)
    {
        ulog_tag_lvl_filter_set(utest_out_filter_tags[i], LOG_FILTER_LVL_ALL);
    }
}

/* Restore the filter settings used before the test. */
static void utest_out_filter_restore(void)
{
    rt_size_t i;

    ulog_global_filter_lvl_set(utest_filter_saved.level);
    ulog_global_filter_tag_set(utest_filter_saved.tag);
    ulog_global_filter_kw_set(utest_filter_saved.keyword);
    for (i = 0; i < UTEST_OUT_FILTER_TAGS_NUM; i++)
    {
        ulog_tag_lvl_filter_set(utest_out_filter_tags[i], utest_filter_saved.tag_level[i]);
    }
}

/* Verify the global level filter drops the log lines above the level, whoever outputs them. */
static void utest_out_filter_level(void)
{
    struct utest_out_line line;

    utest_out_clear();

    /* the filter is reset before the assertions, so the report of a failed assertion is not dropped */
    ulog_global_filter_lvl_set(LOG_LVL_WARNING);
    ulog_output(LOG_LVL_INFO, UTEST_OUT_TAG, RT_TRUE, "dropped info");
    ulog_output(LOG_LVL_DBG, UTEST_OUT_TAG, RT_TRUE, "dropped debug");
    ulog_output_ctx(LOG_LVL_INFO, UTEST_OUT_TAG, "a.c", "dropped_func", 1, RT_TRUE, "dropped ctx info");
    ulog_hexdump(UTEST_OUT_TAG, 8, utest_out_hex_data, sizeof(utest_out_hex_data));
    ulog_global_filter_lvl_set(LOG_FILTER_LVL_ALL);
    uassert_int_equal(utest_out_calls_get(), 0);

    /* the levels not above it are kept */
    ulog_global_filter_lvl_set(LOG_LVL_WARNING);
    ulog_output(LOG_LVL_ERROR, UTEST_OUT_TAG, RT_TRUE, "kept error");
    ulog_output(LOG_LVL_WARNING, UTEST_OUT_TAG, RT_TRUE, "kept warning");
    ulog_global_filter_lvl_set(LOG_FILTER_LVL_ALL);

    uassert_int_equal(utest_out_calls_get(), 2);
    if (utest_out_line_get(&line, 1) != RT_FALSE)
    {
        utest_out_line_verify(&line, LOG_LVL_ERROR, UTEST_OUT_TAG);
        utest_out_text_verify(&line, "kept error" ULOG_NEWLINE_SIGN);
    }
    if (utest_out_line_get(&line, 0) != RT_FALSE)
    {
        utest_out_line_verify(&line, LOG_LVL_WARNING, UTEST_OUT_TAG);
        utest_out_text_verify(&line, "kept warning" ULOG_NEWLINE_SIGN);
    }
}

/* Verify the level filter of a tag drops the log lines of the tag above the level. */
static void utest_out_filter_tag_level(void)
{
    struct utest_out_line line;

    utest_out_clear();

    uassert_int_equal(ulog_tag_lvl_filter_set(UTEST_OUT_FILTER_TAG, LOG_LVL_ERROR), RT_EOK);
    ulog_output(LOG_LVL_WARNING, UTEST_OUT_FILTER_TAG, RT_TRUE, "dropped warning by tag level");
    ulog_output(LOG_LVL_INFO, UTEST_OUT_FILTER_TAG, RT_TRUE, "dropped info by tag level");
    ulog_tag_lvl_filter_set(UTEST_OUT_FILTER_TAG, LOG_FILTER_LVL_ALL);
    uassert_int_equal(utest_out_calls_get(), 0);

    /* the log lines of the tag at the level, and those of the other tags, are kept */
    uassert_int_equal(ulog_tag_lvl_filter_set(UTEST_OUT_FILTER_TAG, LOG_LVL_ERROR), RT_EOK);
    ulog_output(LOG_LVL_ERROR, UTEST_OUT_FILTER_TAG, RT_TRUE, "kept error by tag level");
    ulog_output(LOG_LVL_WARNING, UTEST_OUT_TAG, RT_TRUE, "kept warning of the other tag");
    ulog_tag_lvl_filter_set(UTEST_OUT_FILTER_TAG, LOG_FILTER_LVL_ALL);

    uassert_int_equal(utest_out_calls_get(), 2);
    if (utest_out_line_get(&line, 1) != RT_FALSE)
    {
        utest_out_line_verify(&line, LOG_LVL_ERROR, UTEST_OUT_FILTER_TAG);
        utest_out_text_verify(&line, "kept error by tag level" ULOG_NEWLINE_SIGN);
    }
    if (utest_out_line_get(&line, 0) != RT_FALSE)
    {
        utest_out_line_verify(&line, LOG_LVL_WARNING, UTEST_OUT_TAG);
        utest_out_text_verify(&line, "kept warning of the other tag" ULOG_NEWLINE_SIGN);
    }
}

/*
 * Verify the global tag filter drops the log lines of the other tags.
 * ulog_output() and ulog_output_ctx() check the filter tag on their own, so both output paths are verified.
 */
static void utest_out_filter_tag(void)
{
    struct utest_out_line line;

    utest_out_clear();

    /* the filter tag is not part of the tag of the log lines */
    ulog_global_filter_tag_set(UTEST_OUT_NO_MATCH_TAG);
    ulog_output(LOG_LVL_WARNING, UTEST_OUT_TAG, RT_TRUE, "dropped by the global tag");
    ulog_output_ctx(LOG_LVL_WARNING, UTEST_OUT_TAG, UTEST_OUT_CTX_FILE, UTEST_OUT_CTX_FUNC, UTEST_OUT_CTX_LINE,
                    RT_TRUE, "ctx dropped by the global tag");
    ulog_hexdump(UTEST_OUT_TAG, 8, utest_out_hex_data, 8);
    ulog_global_filter_tag_set("");
    uassert_int_equal(utest_out_calls_get(), 0);

    /* a filter tag which is part of the tag keeps the log lines of both output paths */
    ulog_global_filter_tag_set(UTEST_OUT_MATCH_TAG);
    ulog_output(LOG_LVL_WARNING, UTEST_OUT_TAG, RT_TRUE, "kept by the global tag");
    ulog_output_ctx(LOG_LVL_WARNING, UTEST_OUT_TAG, UTEST_OUT_CTX_FILE, UTEST_OUT_CTX_FUNC, UTEST_OUT_CTX_LINE,
                    RT_TRUE, "ctx kept by the global tag");
    ulog_global_filter_tag_set("");

    uassert_int_equal(utest_out_calls_get(), 2);
    if (utest_out_line_get(&line, 1) != RT_FALSE)
    {
        utest_out_line_verify(&line, LOG_LVL_WARNING, UTEST_OUT_TAG);
        utest_out_text_verify(&line, "kept by the global tag" ULOG_NEWLINE_SIGN);
    }
    if (utest_out_line_get(&line, 0) != RT_FALSE)
    {
        utest_out_line_verify(&line, LOG_LVL_WARNING, UTEST_OUT_TAG);
        utest_out_text_verify(&line, UTEST_OUT_CTX_TEST "ctx kept by the global tag" ULOG_NEWLINE_SIGN);
    }
}

/* Verify the keyword filter drops the log lines which do not hold the keyword. */
static void utest_out_filter_keyword(void)
{
    struct utest_out_line line;

    utest_out_clear();

    ulog_global_filter_kw_set(UTEST_OUT_KEYWORD);
    ulog_output(LOG_LVL_INFO, UTEST_OUT_TAG, RT_TRUE, "no keyword here");
    ulog_hexdump(UTEST_OUT_TAG, 8, utest_out_hex_data, 8);

    /* a dropped log line must not leave the output path guarded, the log lines after it are kept */
    ulog_output(LOG_LVL_INFO, UTEST_OUT_TAG, RT_TRUE, "has the " UTEST_OUT_KEYWORD " inside");
    ulog_output_ctx(LOG_LVL_INFO, UTEST_OUT_TAG, "a.c", "kw_func", 1, RT_TRUE,
                    "ctx has the " UTEST_OUT_KEYWORD " inside");
    ulog_global_filter_kw_set("");

    uassert_int_equal(utest_out_calls_get(), 2);
    if (utest_out_line_get(&line, 1) != RT_FALSE)
    {
        utest_out_line_verify(&line, LOG_LVL_INFO, UTEST_OUT_TAG);
        utest_out_text_verify(&line, "has the " UTEST_OUT_KEYWORD " inside" ULOG_NEWLINE_SIGN);
    }
    if (utest_out_line_get(&line, 0) != RT_FALSE)
    {
        utest_out_line_verify(&line, LOG_LVL_INFO, UTEST_OUT_TAG);
        utest_out_text_verify(&line, "[a.c:1 kw_func()] ctx has the " UTEST_OUT_KEYWORD " inside" ULOG_NEWLINE_SIGN);
    }
}

/* Verify the runtime filters drop the log lines they should drop, and keep the other ones. */
static void ulog_output_filter_test(void)
{
    utest_out_filter_level();
    utest_out_filter_tag_level();
    utest_out_filter_tag();
    utest_out_filter_keyword();
}
#endif /* ULOG_USING_FILTER */

static rt_err_t utest_tc_init(void)
{
#ifdef ULOG_USING_FILTER
    rt_size_t i;
#endif /* ULOG_USING_FILTER */

    utest_out_clear();
    rt_memset(&utest_backend, 0, sizeof(utest_backend));
    utest_backend.output = utest_out_backend_output;
    utest_backend_registered = RT_FALSE;

#ifdef ULOG_USING_FILTER
    /* the filter settings are restored when the test is done */
    utest_filter_saved.level = ulog_global_filter_lvl_get();
    rt_strncpy(utest_filter_saved.tag, ulog_global_filter_tag_get(), sizeof(utest_filter_saved.tag) - 1);
    utest_filter_saved.tag[sizeof(utest_filter_saved.tag) - 1] = '\0';
    rt_strncpy(utest_filter_saved.keyword, ulog_global_filter_kw_get(), sizeof(utest_filter_saved.keyword) - 1);
    utest_filter_saved.keyword[sizeof(utest_filter_saved.keyword) - 1] = '\0';
    for (i = 0; i < UTEST_OUT_FILTER_TAGS_NUM; i++)
    {
        utest_filter_saved.tag_level[i] = ulog_tag_lvl_filter_get(utest_out_filter_tags[i]);
    }
    utest_out_filter_baseline_set();
#endif /* ULOG_USING_FILTER */

#ifdef ULOG_USING_ASYNC_OUTPUT
    /* the log lines are output synchronously, so the test backend is called in the test thread */
    ulog_async_output_enabled(RT_FALSE);
#endif /* ULOG_USING_ASYNC_OUTPUT */

    /* the backend supports the color signs, so it receives the bytes of the output path as they are */
    if (ulog_backend_register(&utest_backend, UTEST_OUT_BACKEND_NAME, RT_TRUE) != RT_EOK)
    {
#ifdef ULOG_USING_ASYNC_OUTPUT
        /* the framework does not call the cleanup when the initialization fails */
        ulog_async_output_enabled(RT_TRUE);
#endif /* ULOG_USING_ASYNC_OUTPUT */
        return -RT_ERROR;
    }
    utest_backend_registered = RT_TRUE;

    /* the log lines of this test are dropped on the console backend */
    utest_console_backend = ulog_backend_find("console");
    if (utest_console_backend != RT_NULL)
    {
        utest_console_filter_old = utest_console_backend->filter;
        ulog_backend_set_filter(utest_console_backend, utest_out_console_filter);
    }

    return RT_EOK;
}

static rt_err_t utest_tc_cleanup(void)
{
    if (utest_backend_registered == RT_TRUE)
    {
        ulog_backend_unregister(&utest_backend);
        utest_backend_registered = RT_FALSE;
    }

    if (utest_console_backend != RT_NULL)
    {
        ulog_backend_set_filter(utest_console_backend, utest_console_filter_old);
        utest_console_backend = RT_NULL;
    }

#ifdef ULOG_USING_FILTER
    /* the filter settings may be changed when the test failed on the way */
    utest_out_filter_restore();
#endif /* ULOG_USING_FILTER */

#ifdef ULOG_USING_ASYNC_OUTPUT
    /* ulog offers no interface to query the setting, so its default value is restored */
    ulog_async_output_enabled(RT_TRUE);
#endif /* ULOG_USING_ASYNC_OUTPUT */

    return RT_EOK;
}

static void testcase(void)
{
    UTEST_UNIT_RUN(ulog_output_plain_test);
    UTEST_UNIT_RUN(ulog_output_ctx_test);
    UTEST_UNIT_RUN(ulog_output_no_ctx_test);
    UTEST_UNIT_RUN(ulog_output_long_test);
    UTEST_UNIT_RUN(ulog_output_nul_test);
    UTEST_UNIT_RUN(ulog_output_nested_test);
    UTEST_UNIT_RUN(ulog_output_empty_test);
    UTEST_UNIT_RUN(ulog_output_hex_test);
#ifdef ULOG_USING_FILTER
    UTEST_UNIT_RUN(ulog_output_filter_test);
#endif /* ULOG_USING_FILTER */
}
UTEST_TC_EXPORT(testcase, "components.utilities.ulog.output", utest_tc_init, utest_tc_cleanup, UTEST_OUT_TIMEOUT);
