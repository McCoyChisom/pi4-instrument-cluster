/* The lite display's renderer (litedisplay/src/lite_render.c). Each test
 * draws one screen into memory and checks single pixels at places taken from
 * lite_layout(), so no window or graphics library is needed. Runs the same
 * on Linux and on QNX. */
#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "litedisplay/lite_model.h"
#include "litedisplay/lite_render.h"

namespace {

class LiteRender : public ::testing::Test {
protected:
    void SetUp() override
    {
        ASSERT_EQ(lite_renderer_init(&r_), 0);
        px_.assign(static_cast<size_t>(LITE_W) * LITE_H, 0u);
        c_ = {px_.data(), LITE_W, LITE_H, LITE_W};
        lite_model_init(&m_);
        lite_model_set_link_up(&m_, true);
    }
    void TearDown() override { lite_renderer_free(&r_); }

    void gauges(uint16_t speed_ckph, uint16_t rpm, uint8_t coolant_raw)
    {
        cl_cluster_gauges_t g{};
        g.vehicle_speed_ckph = speed_ckph;
        g.engine_speed_rpm = rpm;
        g.coolant_raw = coolant_raw;
        g.alive_counter = ctr_;
        cl_can_frame_t f;
        cl_encode_cluster_gauges(&g, &f);
        ASSERT_EQ(lite_model_handle_frame(&m_, &f, 0), CL_DEC_OK);
        ctr_ = static_cast<uint8_t>((ctr_ + 1) & 0x0F);
    }
    void telltales(const cl_cluster_telltales_t &in)
    {
        cl_cluster_telltales_t t = in;
        t.alive_counter = ctr_;
        cl_can_frame_t f;
        cl_encode_cluster_telltales(&t, &f);
        ASSERT_EQ(lite_model_handle_frame(&m_, &f, 0), CL_DEC_OK);
        ctr_ = static_cast<uint8_t>((ctr_ + 1) & 0x0F);
    }
    void running()
    {
        cl_cluster_telltales_t t{};
        t.ignition_on = true;
        t.core_mode = CL_MODE_RUN;
        telltales(t);
    }
    void draw() { lite_render(&r_, &c_, &m_); }
    uint32_t at(int x, int y) const { return px_[static_cast<size_t>(y) * LITE_W + static_cast<size_t>(x)]; }
    int count(const lite_rect_t &b, uint32_t col) const
    {
        int n = 0;
        for (int y = b.y; y < b.y + b.h; y++) {
            for (int x = b.x; x < b.x + b.w; x++) {
                n += at(x, y) == col ? 1 : 0;
            }
        }
        return n;
    }
    /* Pixel on the dial ring at a gauge value. */
    uint32_t ring(int cx, int cy, double value, double max) const
    {
        const double a = lite_gauge_angle_deg(value, max) * std::acos(-1.0) / 180.0;
        const double R = r_.layout.dial_r;
        return at(static_cast<int>(std::floor(cx + R * std::cos(a))), static_cast<int>(std::floor(cy + R * std::sin(a))));
    }

    lite_renderer_t r_{};
    std::vector<uint32_t> px_;
    lite_canvas_t c_{};
    lite_model_t m_{};
    uint8_t ctr_ = 0;
};

uint32_t mix18(uint32_t col)
{
    /* The lit telltale fill: 18 % of the colour over the background. */
    uint32_t out = 0;
    for (unsigned sh = 0; sh <= 16; sh += 8) {
        const double d = (LITE_COL_BG >> sh) & 0xFF, s = (col >> sh) & 0xFF;
        out |= (static_cast<uint32_t>(d + (s - d) * 0.18 + 0.5) & 0xFF) << sh;
    }
    return out;
}

}  // namespace

TEST(LiteGauge, AngleCoversTheQtSweep)
{
    EXPECT_DOUBLE_EQ(lite_gauge_angle_deg(0, LITE_SPEED_MAX), 150.0);
    EXPECT_DOUBLE_EQ(lite_gauge_angle_deg(120, LITE_SPEED_MAX), 270.0); /* straight up */
    EXPECT_DOUBLE_EQ(lite_gauge_angle_deg(240, LITE_SPEED_MAX), 390.0);
    EXPECT_DOUBLE_EQ(lite_gauge_angle_deg(-5, LITE_SPEED_MAX), 150.0); /* clamped */
    EXPECT_DOUBLE_EQ(lite_gauge_angle_deg(9000, LITE_RPM_MAX), 390.0);
}

TEST(LiteLayout, EverythingFitsOnTheScreenWithoutOverlap)
{
    lite_layout_t l;
    lite_layout(&l);
    for (int i = 0; i < LITE_TT_COUNT; i++) {
        EXPECT_GE(l.telltale[i].x, 0);
        EXPECT_LE(l.telltale[i].x + l.telltale[i].w, LITE_W);
        if (i > 0) {
            EXPECT_LT(l.telltale[i - 1].x + l.telltale[i - 1].w, l.telltale[i].x);
        }
    }
    EXPECT_LE(l.speed_cx + l.dial_r + 6, l.mode_text.x);  /* left dial ends before the centre panel */
    EXPECT_GE(l.rpm_cx - l.dial_r - 6, l.mode_text.x + l.mode_text.w);
    EXPECT_LE(l.banner.y + l.banner.h, LITE_H);
}

TEST_F(LiteRender, NoDataShowsBannerNoNeedlesAndDashes)
{
    draw(); /* nothing received yet */
    const lite_layout_t &l = r_.layout;
    EXPECT_EQ(at(5, 5), LITE_COL_BG);
    EXPECT_EQ(at(l.banner.x + 6, l.banner.y + l.banner.h / 2), LITE_COL_BANNER_BG);
    EXPECT_GT(count(l.banner, LITE_COL_BANNER_TEXT), 100);
    /* No needle: never a fake zero */
    EXPECT_EQ(at(l.speed_cx, l.speed_cy - 100), LITE_COL_BG);
    EXPECT_EQ(ring(l.speed_cx, l.speed_cy, 1, LITE_SPEED_MAX), LITE_COL_TRACK);
    /* "--" in the dim colour, no bright digits */
    EXPECT_GT(count(l.speed_value, LITE_COL_VALUE_DIM), 50);
    EXPECT_EQ(count(l.speed_value, LITE_COL_VALUE), 0);
    EXPECT_GT(count(l.mode_text, LITE_COL_RED), 50); /* NO DATA in red */
}

TEST_F(LiteRender, SpeedNeedleAndArcFollowTheValue)
{
    gauges(12000, 3000, 130); /* 120 km/h: needle straight up */
    running();
    draw();
    const lite_layout_t &l = r_.layout;
    EXPECT_EQ(at(l.speed_cx, l.speed_cy - 100), LITE_COL_NEEDLE);
    EXPECT_EQ(at(l.speed_cx + 30, l.speed_cy - 100), LITE_COL_BG);
    EXPECT_EQ(ring(l.speed_cx, l.speed_cy, 60, LITE_SPEED_MAX), LITE_COL_ARC);   /* below the value: lit */
    EXPECT_EQ(ring(l.speed_cx, l.speed_cy, 180, LITE_SPEED_MAX), LITE_COL_TRACK); /* above: track */
    EXPECT_GT(count(l.speed_value, LITE_COL_VALUE), 200);
    EXPECT_EQ(count(l.banner, LITE_COL_BANNER_BG), 0);
}

TEST_F(LiteRender, RpmArcTurnsRedInTheRedZone)
{
    gauges(5000, 7000, 130);
    running();
    draw();
    const lite_layout_t &l = r_.layout;
    EXPECT_EQ(ring(l.rpm_cx, l.rpm_cy, 3000, LITE_RPM_MAX), LITE_COL_RED);
    EXPECT_EQ(ring(l.rpm_cx, l.rpm_cy, 7500, LITE_RPM_MAX), LITE_COL_REDZONE); /* unlit red zone */
    gauges(5000, 3000, 130);
    draw();
    EXPECT_EQ(ring(l.rpm_cx, l.rpm_cy, 2500, LITE_RPM_MAX), LITE_COL_ARC);
}

TEST_F(LiteRender, InvalidSpeedHidesOnlyThatNeedle)
{
    gauges(CL_U16_INVALID, 3000, 130);
    running();
    draw();
    const lite_layout_t &l = r_.layout;
    EXPECT_EQ(at(l.speed_cx, l.speed_cy - 100), LITE_COL_BG);
    EXPECT_EQ(count(l.speed_value, LITE_COL_VALUE), 0);
    EXPECT_GT(count(l.rpm_value, LITE_COL_VALUE), 200);
}

TEST_F(LiteRender, TelltalesLightInTheirColours)
{
    gauges(5000, 1000, 130);
    cl_cluster_telltales_t t{};
    t.ignition_on = true;
    t.core_mode = CL_MODE_RUN;
    t.low_beam = true;
    t.mil = true;
    t.turn_left_lamp = true;
    telltales(t);
    draw();
    const lite_layout_t &l = r_.layout;
    const lite_rect_t &low = l.telltale[LITE_TT_LOW], &high = l.telltale[LITE_TT_HIGH], &mil = l.telltale[LITE_TT_MIL];
    EXPECT_EQ(at(low.x + 1, low.y + low.h / 2), LITE_COL_GREEN); /* border */
    EXPECT_EQ(at(low.x + 4, low.y + low.h / 2), mix18(LITE_COL_GREEN)); /* fill */
    EXPECT_EQ(at(mil.x + 1, mil.y + mil.h / 2), LITE_COL_AMBER);
    EXPECT_EQ(at(high.x + 1, high.y + high.h / 2), LITE_COL_DIM); /* unlit */
    EXPECT_EQ(at(high.x + 4, high.y + high.h / 2), LITE_COL_BG);
    const lite_rect_t &left = l.telltale[LITE_TT_LEFT], &right = l.telltale[LITE_TT_RIGHT];
    EXPECT_EQ(at(left.x + 38, left.y + 20), LITE_COL_GREEN);
    EXPECT_EQ(at(right.x + right.w - 38, right.y + 20), LITE_COL_TRACK);
}

TEST_F(LiteRender, StaleTelltalesShowUnlit)
{
    cl_cluster_telltales_t t{};
    t.hazard_active = true;
    t.core_mode = CL_MODE_RUN;
    telltales(t);
    lite_model_tick(&m_, CL_TELLTALES_TIMEOUT_MS);
    draw();
    const lite_rect_t &hz = r_.layout.telltale[LITE_TT_HAZARD];
    EXPECT_EQ(at(hz.x + 1, hz.y + hz.h / 2), LITE_COL_DIM);
}

TEST_F(LiteRender, CoolantBarLengthAndColour)
{
    gauges(5000, 1000, 85 + CL_COOLANT_OFFSET_C); /* half way from 40 to 130 C */
    running();
    draw();
    const lite_rect_t &b = r_.layout.coolant_bar;
    EXPECT_EQ(at(b.x + 50, b.y + 5), LITE_COL_GREEN);
    EXPECT_EQ(at(b.x + 170, b.y + 5), LITE_COL_DIM);
    gauges(5000, 1000, 120 + CL_COOLANT_OFFSET_C); /* hot: red */
    draw();
    EXPECT_EQ(at(b.x + 50, b.y + 5), LITE_COL_RED);
    EXPECT_GT(count(r_.layout.coolant_text, LITE_COL_RED), 50);
}

TEST_F(LiteRender, LinkDownTextOnlyWhenTheLinkIsDown)
{
    gauges(5000, 1000, 130);
    running();
    draw();
    EXPECT_EQ(count(r_.layout.link_text, LITE_COL_RED), 0);
    lite_model_set_link_up(&m_, false);
    draw();
    EXPECT_GT(count(r_.layout.link_text, LITE_COL_RED), 100);
}

TEST_F(LiteRender, DegradedModeInAmber)
{
    gauges(5000, 1000, 130);
    cl_cluster_telltales_t t{};
    t.core_mode = CL_MODE_DEGRADED;
    t.ecu_comm_fault = true;
    telltales(t);
    draw();
    EXPECT_GT(count(r_.layout.mode_text, LITE_COL_AMBER), 50);
    const lite_rect_t &ecu = r_.layout.telltale[LITE_TT_ECU];
    EXPECT_EQ(at(ecu.x + 1, ecu.y + ecu.h / 2), LITE_COL_RED);
}

TEST_F(LiteRender, StaysInsideACanvasWithPadding)
{
    /* Screen buffers can have rows longer than the picture: nothing may be
     * drawn into the padding. */
    const int stride = LITE_W + 16;
    std::vector<uint32_t> buf(static_cast<size_t>(stride) * LITE_H, 0xDEADBEEFu);
    lite_canvas_t c = {buf.data(), LITE_W, LITE_H, stride};
    gauges(24000, 8000, 160);
    running();
    lite_render(&r_, &c, &m_);
    for (int y = 0; y < LITE_H; y++) {
        for (int x = LITE_W; x < stride; x++) {
            ASSERT_EQ(buf[static_cast<size_t>(y) * stride + x], 0xDEADBEEFu) << "x=" << x << " y=" << y;
        }
    }
}

TEST_F(LiteRender, WritesAPpmSnapshot)
{
    gauges(8850, 2500, 130);
    running();
    draw();
    const std::string path = ::testing::TempDir() + "lite_render_test.ppm";
    ASSERT_EQ(lite_write_ppm(&c_, path.c_str()), 0);
    FILE *f = std::fopen(path.c_str(), "rb");
    ASSERT_NE(f, nullptr);
    char head[16] = {};
    ASSERT_EQ(std::fread(head, 1, 15, f), 15u);
    EXPECT_STREQ(head, "P6\n1280 480\n255");
    std::fseek(f, 0, SEEK_END);
    EXPECT_EQ(std::ftell(f), 16L + 1280L * 480L * 3L);
    /* First pixel: the background, as R, G, B bytes */
    std::fseek(f, 16, SEEK_SET);
    unsigned char rgb[3] = {};
    ASSERT_EQ(std::fread(rgb, 1, 3, f), 3u);
    EXPECT_EQ(rgb[0], (LITE_COL_BG >> 16) & 0xFF);
    EXPECT_EQ(rgb[1], (LITE_COL_BG >> 8) & 0xFF);
    EXPECT_EQ(rgb[2], LITE_COL_BG & 0xFF);
    std::fclose(f);
    std::remove(path.c_str());
    EXPECT_LT(lite_write_ppm(&c_, "/nonexistent-dir/x.ppm"), 0);
}
