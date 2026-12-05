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
 * Test Case Name: Ulog Hexdump Test
 *
 * Test Objectives:
 *   With the zero-width regression check enabled, verify that width 0 selects width 16.
 *   Verify the line count and the address column of every line dumped with a normal width.
 *   Lock the current behaviour of the address column, it holds the offset of the line in the dumped buffer.
 *   Prevent regression of the zero width fix implemented in components/utilities/ulog/ulog.c.
 *
 * Test Scenarios:
 *   Register a test backend, its output callback copies every received line and records the level, the tag,
 *   the raw flag and the length of it.
 *   Drop the dumped lines on the console backend, so the lines going to the console do not flood it.
 *   Dump a buffer with the width 0, with the width 8, with a width larger than the buffer and with the size 0.
 *   Dump a buffer whose lines are longer than the log line buffer of ulog.
 *   Check the lines received by the test backend after every dump.
 *
 * Verification Metrics:
 *   All uassert assertions pass without failure
 *   A dump with the width 0 returns, and the number of the lines is the one of the width 16
 *   The address column of every received line equals the offset of the line in the dumped buffer
 *   Every received line is a debug log of the tag of the test, and it is not a raw log
 *   The length of every received line is not larger than ULOG_LINE_BUF_SIZE
 *
 * Dependencies:
 *   Enable ulog (RT-Thread Components -> Utilities -> Enable ulog)
 *   Hex Dump Test (RT-Thread Utestcases -> Kernel Components -> Ulog Test -> Hex Dump Test)
 *
 * Expected Results:
 *   [  PASSED  ] [ result   ] testcase (components.utilities.ulog.hex_dump)
 */

#include <rtthread.h>
#include <ulog.h>
#include "utest.h"

#define UTEST_ULOG_BACKEND_NAME      "utest_hex" /**< name of the test backend */
#define UTEST_ULOG_HEX_TAG           "utest_hex" /**< tag of the dumped lines */
#define UTEST_ULOG_HEX_DEFAULT_WIDTH 16          /**< width used by ulog_hexdump() when the width is 0 */
#define UTEST_ULOG_HEX_SIZE          33          /**< byte count of the buffer dumped with the normal widths */

/*
 * Every line of the long dump is longer than the log line buffer, three characters are printed per byte.
 * The buffer of the long dump holds two full lines and one more byte.
 */
#define UTEST_ULOG_HEX_LONG_WIDTH    ULOG_LINE_BUF_SIZE /**< width of the long dump */
#define UTEST_ULOG_HEX_LONG_SIZE     (UTEST_ULOG_HEX_LONG_WIDTH * 2 + 1)
#ifdef ULOG_USING_COLOR
#define UTEST_ULOG_HEX_TAIL_RESERVE sizeof("\033[0m")
#else
#define UTEST_ULOG_HEX_TAIL_RESERVE sizeof("")
#endif

/* Two complete rows and a partial row: hex, group spacing, padding and ASCII. */
static const char * const utest_hex_rows[] = {
    "00 01 1F 20 41 7E 7F FF    ... A~..",
    "61 62 63 64 65 66 67 68    abcdefgh",
    "49 4A 00 4C                IJ.L",
};
static const rt_uint8_t utest_hex_content[] = {
    0x00,
    0x01,
    0x1f,
    ' ',
    'A',
    '~',
    0x7f,
    0xff,
    'a',
    'b',
    'c',
    'd',
    'e',
    'f',
    'g',
    'h',
    'I',
    'J',
    0x00,
    'L',
};

/* statistics collected by the output callback of the test backend */
struct utest_ulog_hex_stat
{
    rt_uint32_t lines;          /* received lines holding the tag of the test */
    rt_uint32_t raw_lines;      /* received lines of the test flagged as raw */
    rt_uint32_t level_errors;   /* received lines of the test with another level than debug */
    rt_uint32_t addr_errors;    /* received lines of the test whose address column is not the offset of the line */
    rt_uint32_t content_errors;
    rt_uint32_t overlong_lines; /* received lines of the test longer than the log line buffer */
    rt_uint32_t max_len;        /* largest length of the received lines of the test */
    rt_uint32_t min_len;        /* smallest length of the received lines of the test */
};

static struct ulog_backend utest_backend;
static struct utest_ulog_hex_stat utest_stat;
static RT_DEFINE_SPINLOCK(utest_stat_lock);
static rt_bool_t utest_backend_registered;
static ulog_backend_t utest_console_backend;
static ulog_backend_filter_t utest_console_filter_old;
static rt_uint32_t utest_hex_width; /* width the received lines are checked with */
static rt_uint32_t utest_hex_size;  /* size of the buffer being dumped */
static rt_bool_t utest_hex_check_content;
static rt_uint8_t utest_hex_buf[UTEST_ULOG_HEX_SIZE];
static rt_uint8_t utest_hex_long_buf[UTEST_ULOG_HEX_LONG_SIZE];

/* Take a snapshot of the statistics. */
static void utest_stat_get(struct utest_ulog_hex_stat *stat)
{
    rt_base_t level;

    level = rt_spin_lock_irqsave(&utest_stat_lock);
    rt_memcpy(stat, &utest_stat, sizeof(*stat));
    rt_spin_unlock_irqrestore(&utest_stat_lock, level);
}

/* Clear the statistics. */
static void utest_stat_clear(void)
{
    rt_base_t level;

    level = rt_spin_lock_irqsave(&utest_stat_lock);
    rt_memset(&utest_stat, 0, sizeof(utest_stat));
    utest_stat.min_len = (rt_uint32_t)-1;
    rt_spin_unlock_irqrestore(&utest_stat_lock, level);
}

/*
 * Drop the dumped lines on the console backend, they are checked by the test backend.
 * A dump which does not return would write the console endlessly otherwise.
 */
static rt_bool_t utest_console_filter(struct ulog_backend *backend, rt_uint32_t level, const char *tag,
                                      rt_bool_t is_raw, const char *log, rt_size_t len)
{
    if ((tag != RT_NULL) && (rt_strcmp(tag, UTEST_ULOG_HEX_TAG) == 0))
    {
        return RT_FALSE;
    }

    return utest_console_filter_old == RT_NULL || utest_console_filter_old(backend, level, tag, is_raw, log, len);
}

/**
 * @brief    Convert the hexadecimal number at the start of the text.
 *
 * @note     The text stops before the first character which is not a hexadecimal digit.
 *
 * @param    text is the pointer to the text, it is moved behind the number.
 * @param    number is the pointer to the converted number.
 *
 * @return   RT_TRUE when the text starts with a hexadecimal digit.
 */
static rt_bool_t utest_hex_number_get(const char **text, rt_uint32_t *number)
{
    rt_uint32_t value = 0;
    rt_uint32_t digits = 0;
    char ch;

    while ((ch = **text) != '\0')
    {
        rt_uint32_t digit;

        if ((ch >= '0') && (ch <= '9'))
        {
            digit = ch - '0';
        }
        else if ((ch >= 'A') && (ch <= 'F'))
        {
            digit = ch - 'A' + 10;
        }
        else if ((ch >= 'a') && (ch <= 'f'))
        {
            digit = ch - 'a' + 10;
        }
        else
        {
            break;
        }

        value = value * 16 + digit;
        digits++;
        (*text)++;
    }

    *number = value;

    return (digits > 0) ? RT_TRUE : RT_FALSE;
}

/**
 * @brief    Get the address range of a dumped line.
 *
 * @note     The range follows the log head in the format "0000-0010: ", and its values are the offsets of the line
 *           in the dumped buffer. So the address column of a line is checked against the offset of the line.
 *
 * @param    text is the terminated text of the received line.
 * @param    addr is the pointer to the address the line starts with.
 * @param    end is the pointer to the address after the line.
 *
 * @return   The text following the address column, or RT_NULL if it is invalid.
 */
static const char *utest_hex_addr_get(const char *text, rt_uint32_t *addr, rt_uint32_t *end)
{
    const char *cur = rt_strstr(text, ": ");

    if (cur == RT_NULL)
    {
        return RT_NULL;
    }
    cur += 2;

    if ((utest_hex_number_get(&cur, addr) == RT_FALSE) || (*cur != '-'))
    {
        return RT_NULL;
    }
    cur++;

    if ((utest_hex_number_get(&cur, end) == RT_FALSE) || (cur[0] != ':') || (cur[1] != ' '))
    {
        return RT_NULL;
    }

    return cur + 2;
}

static rt_bool_t utest_hex_row_matches(const char *text, const char *content, rt_size_t len, rt_size_t row)
{
    const rt_size_t newline_len = sizeof(ULOG_NEWLINE_SIGN) - 1;
    const rt_size_t head_len = content - text;
    rt_size_t body_len, room;

    if (row >= sizeof(utest_hex_rows) / sizeof(utest_hex_rows[0]) ||
        head_len + UTEST_ULOG_HEX_TAIL_RESERVE + newline_len >= ULOG_LINE_BUF_SIZE)
    {
        return RT_FALSE;
    }
    room = ULOG_LINE_BUF_SIZE - head_len - UTEST_ULOG_HEX_TAIL_RESERVE - newline_len;
    body_len = rt_strlen(utest_hex_rows[row]);
    if (body_len > room)
    {
        body_len = room;
    }
    return len == head_len + body_len + newline_len &&
           rt_memcmp(content, utest_hex_rows[row], body_len) == 0 &&
           rt_memcmp(content + body_len, ULOG_NEWLINE_SIGN, newline_len) == 0;
}

/**
 * @brief    Output callback of the test backend.
 *
 * @note     Every line holding the tag of the test is checked against the dump in progress, the statistics are
 *           protected by a spin lock. The log line is not terminated.
 *
 * @param    backend is the test backend, it is not used.
 * @param    level is the level of the log line.
 * @param    tag is the tag of the log line.
 * @param    is_raw tells whether the log line is a raw log.
 * @param    log points to the text of the log line.
 * @param    len is the byte count of the text.
 */
static void utest_backend_output(struct ulog_backend *backend, rt_uint32_t level, const char *tag,
                                 rt_bool_t is_raw, const char *log, rt_size_t len)
{
    static char text[ULOG_LINE_BUF_SIZE + 1];
    rt_base_t irq_level;
    rt_size_t copy_len;
    const char *content;
    rt_uint32_t addr = 0;
    rt_uint32_t end = 0;
    rt_uint32_t offset, last;

    RT_UNUSED(backend);

    if ((tag == RT_NULL) || (rt_strcmp(tag, UTEST_ULOG_HEX_TAG) != 0))
    {
        return;
    }

    irq_level = rt_spin_lock_irqsave(&utest_stat_lock);
    copy_len = (len < sizeof(text) - 1) ? len : (sizeof(text) - 1);
    rt_memcpy(text, log, copy_len);
    text[copy_len] = '\0';

    utest_stat.lines++;
    if (is_raw != RT_FALSE)
    {
        utest_stat.raw_lines++;
    }
    if (level != LOG_LVL_DBG)
    {
        utest_stat.level_errors++;
    }
    if (len > utest_stat.max_len)
    {
        utest_stat.max_len = len;
    }
    if (len < utest_stat.min_len)
    {
        utest_stat.min_len = len;
    }
    if (len > ULOG_LINE_BUF_SIZE)
    {
        utest_stat.overlong_lines++;
    }

    /* the address column holds the offset of the line in the dumped buffer, and the offset after the line */
    offset = (utest_stat.lines - 1) * utest_hex_width;
    last = offset + utest_hex_width;
    if (last > utest_hex_size)
    {
        last = utest_hex_size;
    }
    content = utest_hex_addr_get(text, &addr, &end);
    if ((content == RT_NULL) || (addr != offset) || (end != last))
    {
        utest_stat.addr_errors++;
    }
    if (utest_hex_check_content && content != RT_NULL &&
        !utest_hex_row_matches(text, content, len, utest_stat.lines - 1))
    {
        utest_stat.content_errors++;
    }

    rt_spin_unlock_irqrestore(&utest_stat_lock, irq_level);
}

/* Dump the buffer with the width, then take a snapshot of the statistics of the lines received. */
static void utest_hex_dump(rt_size_t width, const rt_uint8_t *buf, rt_size_t size, rt_uint32_t check_width,
                           struct utest_ulog_hex_stat *stat)
{
    /* the lines are checked with the width ulog_hexdump() really uses */
    utest_hex_width = check_width;
    utest_hex_size = size;
    utest_hex_check_content = buf == utest_hex_content;
    utest_stat_clear();

    ulog_hexdump(UTEST_ULOG_HEX_TAG, width, buf, size);

    rt_memset(stat, 0, sizeof(*stat));
    utest_stat_get(stat);
}

/* Verify the properties shared by the lines of every dump. */
static void utest_hex_verify_common(const struct utest_ulog_hex_stat *stat)
{
    /* the dump is a debug log of the tag of the test, and it is not a raw log */
    uassert_int_equal(stat->raw_lines, 0);
    uassert_int_equal(stat->level_errors, 0);

    /* the address column of every line holds the offset of the line in the dumped buffer */
    uassert_int_equal(stat->addr_errors, 0);
    uassert_int_equal(stat->content_errors, 0);

    /* every line fits in the log line buffer of ulog */
    uassert_int_equal(stat->overlong_lines, 0);
    uassert_true(stat->max_len <= ULOG_LINE_BUF_SIZE);
}

#ifdef RT_UTEST_ULOG_HEX_DUMP_ZERO_WIDTH
/* Verify a dump with the width 0 returns, and that the default width is used. */
static void ulog_hexdump_zero_width_test(void)
{
    struct utest_ulog_hex_stat stat;

    /* the line loop never moved on with the width 0 before the fix, the dump did not return */
    utest_hex_dump(0, utest_hex_buf, sizeof(utest_hex_buf), UTEST_ULOG_HEX_DEFAULT_WIDTH, &stat);

    /* the lines are the ones of the default width 16 */
    uassert_int_equal(stat.lines, 3);
    utest_hex_verify_common(&stat);
}
#endif

/* Verify the lines of a dump with a normal width. */
static void ulog_hexdump_width_test(void)
{
    struct utest_ulog_hex_stat stat;

    utest_hex_dump(8, utest_hex_content, sizeof(utest_hex_content), 8, &stat);

    /* the last line holds the remaining 4 bytes */
    uassert_int_equal(stat.lines, 3);
    utest_hex_verify_common(&stat);
}

/*
 * Verify nothing is output for an empty buffer.
 * The line loop has nothing to do when the size is 0, ulog_hexdump() does not output a line for it.
 */
static void ulog_hexdump_empty_test(void)
{
    struct utest_ulog_hex_stat stat;

    utest_hex_dump(8, utest_hex_buf, 0, 8, &stat);

    uassert_int_equal(stat.lines, 0);
    utest_hex_verify_common(&stat);
}

/* Verify a buffer shorter than the width is dumped in one line. */
static void ulog_hexdump_short_test(void)
{
    struct utest_ulog_hex_stat stat;

    utest_hex_dump(16, utest_hex_buf, 5, 16, &stat);

    uassert_int_equal(stat.lines, 1);
    utest_hex_verify_common(&stat);
}

/* Verify every line of a dump whose lines are longer than the log line buffer is cut to the buffer size. */
static void ulog_hexdump_long_test(void)
{
    struct utest_ulog_hex_stat stat;

    /* every line prints three characters per byte, so every line is longer than the log line buffer */
    utest_hex_dump(UTEST_ULOG_HEX_LONG_WIDTH, utest_hex_long_buf, sizeof(utest_hex_long_buf),
                   UTEST_ULOG_HEX_LONG_WIDTH, &stat);

    /* the last line holds the remaining byte */
    uassert_int_equal(stat.lines, 3);
    utest_hex_verify_common(&stat);

    /* every line is cut, its length is close to the size of the log line buffer */
    uassert_int_equal(stat.min_len, ULOG_LINE_BUF_SIZE - UTEST_ULOG_HEX_TAIL_RESERVE);
    uassert_int_equal(stat.max_len, stat.min_len);
}

static rt_err_t utest_tc_init(void)
{
    rt_uint32_t i;

#if defined(ULOG_USING_ASYNC_OUTPUT) && !defined(RT_USING_CI_ACTION)
    return RT_EOK;
#endif

#if defined(ULOG_USING_ASYNC_OUTPUT) && defined(RT_USING_CI_ACTION)
    /* Flush while async is enabled; disabling it also stops queue consumption. */
    ulog_flush();
    ulog_async_output_enabled(RT_FALSE);
#endif

    utest_stat_clear();
    rt_memset(&utest_backend, 0, sizeof(utest_backend));
    utest_backend.output = utest_backend_output;
    utest_backend_registered = RT_FALSE;
    utest_console_backend = RT_NULL;

    /* the bytes of the dumped buffers are their indexes in the buffer */
    for (i = 0; i < sizeof(utest_hex_buf); i++)
    {
        utest_hex_buf[i] = (rt_uint8_t)i;
    }
    for (i = 0; i < sizeof(utest_hex_long_buf); i++)
    {
        utest_hex_long_buf[i] = (rt_uint8_t)i;
    }

    if (ulog_backend_register(&utest_backend, UTEST_ULOG_BACKEND_NAME, RT_FALSE) != RT_EOK)
    {
#if defined(ULOG_USING_ASYNC_OUTPUT) && defined(RT_USING_CI_ACTION)
        /* the framework does not call the cleanup when the initialization fails */
        ulog_async_output_enabled(RT_TRUE);
#endif
        return -RT_ERROR;
    }
    utest_backend_registered = RT_TRUE;

    /* the dumped lines are dropped on the console backend */
    utest_console_backend = ulog_backend_find("console");
    if (utest_console_backend != RT_NULL)
    {
        utest_console_filter_old = utest_console_backend->filter;
        ulog_backend_set_filter(utest_console_backend, utest_console_filter);
    }

    return RT_EOK;
}

static rt_err_t utest_tc_cleanup(void)
{
#if defined(ULOG_USING_ASYNC_OUTPUT) && !defined(RT_USING_CI_ACTION)
    return RT_EOK;
#endif

    if (utest_console_backend != RT_NULL)
    {
        ulog_backend_set_filter(utest_console_backend, utest_console_filter_old);
        utest_console_backend = RT_NULL;
    }

    if (utest_backend_registered == RT_TRUE)
    {
        ulog_backend_unregister(&utest_backend);
        utest_backend_registered = RT_FALSE;
    }

#if defined(ULOG_USING_ASYNC_OUTPUT) && defined(RT_USING_CI_ACTION)
    /* CI runs with the startup async setting. */
    ulog_async_output_enabled(RT_TRUE);
#endif

    return RT_EOK;
}

static void testcase(void)
{
#if defined(ULOG_USING_ASYNC_OUTPUT) && !defined(RT_USING_CI_ACTION)
    /* The public API cannot save and restore the current async setting. */
    rt_kprintf("Skipped ulog utest: synchronous capture requires CI with a known async setting.\n");
    return;
#endif

#ifdef RT_UTEST_ULOG_HEX_DUMP_ZERO_WIDTH
    UTEST_UNIT_RUN(ulog_hexdump_zero_width_test);
#endif
    UTEST_UNIT_RUN(ulog_hexdump_width_test);
    UTEST_UNIT_RUN(ulog_hexdump_empty_test);
    UTEST_UNIT_RUN(ulog_hexdump_short_test);
    UTEST_UNIT_RUN(ulog_hexdump_long_test);
}
UTEST_TC_EXPORT(testcase, "components.utilities.ulog.hex_dump", utest_tc_init, utest_tc_cleanup, 10);
