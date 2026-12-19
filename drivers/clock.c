#include "core.h"
#include "system_tools.h"

#define QUARTER_TICKS 500000UL
#define RTC_STALL_QUARTERS 32
#define NO_RTC 0xffffffffUL

i16 network_zone = 3;
u32 rtc_now;
u16 clock_seconds, clock_quarters;
u8 clock_elapsed;

u8 clock_second, clock_minute, clock_hour, clock_manual;
u16 clock_date = 0xffff;
static u8 started, quarters, rtc_idle;
static u16 last_counter;
static u32 ticks, whole_quarters, last_rtc = NO_RTC;

static u32 packed_time(u8 hour, u8 minute, u8 second)
{
    return ((u32)hour << 16) | ((u16)minute << 8) | second;
}

static u8 from_bcd(u8 value)
{
    return (value & 15) < 10 ? (value >> 4) * 10 + (value & 15) : 255;
}

static u32 read_rtc(void)
{
    /* CLK.MAC opens the active-low RTC gate through PC0 of the 8255. */
    u16 ppi = (u8)MMIO16(PPI_C);
    MMIO16(PPI_C) = ppi & ~RTC_DISABLE;
    /* A0 is part of the RTC register address. A word cycle reads AD0–AD7. */
    u16 mode;
    __asm__ volatile ("mov *%1,%0" : "=r"(mode) : "i"(RTC_B) : "memory");
    u8 a = MMIO16(RTC_A);
    u8 second = MMIO16(RTC_SEC);
    u8 minute = MMIO16(RTC_MIN);
    u8 hour = MMIO16(RTC_HOUR);
    u8 end = MMIO16(RTC_SEC);
    u8 busy = MMIO16(RTC_A);
    MMIO16(PPI_C) = ppi;

    /* DV=010 selects the 32 kHz crystal. The open bus echoes 012 instead. */
    if ((a & 0160) != 0040 || ((a | busy) & 0200) || second != end ||
        (mode & 0202) != 2)
        return NO_RTC;
    if (!(mode & 4)) {
        second = from_bcd(second);
        minute = from_bcd(minute);
        hour = from_bcd(hour);
    }
    if (second >= 60 || minute >= 60 || hour >= 24)
        return NO_RTC;
    return packed_time(hour, minute, second);
}

static void refresh_clock(void)
{
    if (clock_manual) {
        clock_elapsed = 0;
        rtc_now = packed_time(clock_hour, clock_minute, clock_second);
        return;
    }
    u32 current = read_rtc();
    if (current != NO_RTC && current != last_rtc) {
        last_rtc = current;
        rtc_idle = 0;
    } else if (rtc_idle < RTC_STALL_QUARTERS) {
        ++rtc_idle;
    }
    clock_elapsed = last_rtc == NO_RTC || rtc_idle == RTC_STALL_QUARTERS;
    rtc_now = clock_elapsed ? packed_time(clock_hour, clock_minute, clock_second) : last_rtc;
}

static u16 counter_read(void)
{
    MMIO16(PIT_CONTROL) = 0; /* Latch channel 0 before reading both bytes. */
    u8 low = MMIO16(PIT_COUNTER_0);
    u8 high = MMIO16(PIT_COUNTER_0);
    return low | ((u16)high << 8);
}

void clock_init(void)
{
    /* D16 channel 0 runs at 2 MHz. Hold the connected D24 output low. */
    MMIO16(PIT_MIXER) = 0060;
    MMIO16(PIT_CONTROL) = 0064;
    MMIO16(PIT_COUNTER_0) = 0;
    MMIO16(PIT_COUNTER_0) = 0;
    last_counter = counter_read();
    started = 1;
    refresh_clock();
}

void clock_sample(void)
{
    if (!started)
        return;
    u16 counter = counter_read();
    ticks += (u16)(last_counter - counter);
    last_counter = counter;
    if (ticks < QUARTER_TICKS)
        return;
    ticks -= QUARTER_TICKS;
    whole_quarters += QUARTER_TICKS;
    ++clock_quarters;
    if (++quarters == 4) {
        quarters = 0;
        ++clock_seconds;
        if (++clock_second == 60) {
            clock_second = 0;
            if (++clock_minute == 60) {
                clock_minute = 0;
                if (++clock_hour == (clock_manual ? 24 : 100)) {
                    clock_hour = 0;
                    if (clock_manual && clock_date < 36524)
                        ++clock_date;
                }
            }
        }
    }
    refresh_clock();
}

u32 clock_ticks(void)
{
    clock_sample();
    return whole_quarters + ticks;
}

/* Read the cached PIT count in 32.768 ms units, without polling another port. */
u16 clock_panel_tick(void)
{
    return (whole_quarters + ticks) >> 16;
}
