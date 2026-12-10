// test_mixer_groups.cpp - group tagging and gain math for the mixer's
// SAMPLE / CHIP group volumes. Build with build_mixer_groups.bat.
#include "../mixer_groups.h"
#include "microtest.h"
#include <cmath>

// Exact float comparison (CHECK_EQ truncates to long long, useless for gains).
#define CHECK_FEQ(a, b) CHECK((a) == (b))

static bool near(float a, float b, float tol = 0.002f) { return std::fabs(a - b) <= tol; }

static void test_group_for_start_tags_by_start_function()
{
    // A stream on a chip channel is CHIP; a sample anywhere below the
    // reserved range is SAMPLE regardless of the channel number.
    CHECK_EQ(mixer_group_for_start(9,  /*is_stream=*/true),  (int)MIXER_GROUP_CHIP);
    CHECK_EQ(mixer_group_for_start(12, /*is_stream=*/true),  (int)MIXER_GROUP_CHIP);
    CHECK_EQ(mixer_group_for_start(0,  /*is_stream=*/false), (int)MIXER_GROUP_SAMPLE);
    CHECK_EQ(mixer_group_for_start(8,  /*is_stream=*/false), (int)MIXER_GROUP_SAMPLE);
    CHECK_EQ(mixer_group_for_start(12, /*is_stream=*/false), (int)MIXER_GROUP_SAMPLE);
}

static void test_group_for_start_reserved_channels_are_untouched()
{
    // 17..19 are the ambient loops; setup_ambient already scales them by
    // noisevol, so they must not also pick up a group gain.
    for (int ch = MIXER_FIRST_RESERVED_CHANNEL; ch < 20; ++ch) {
        CHECK_EQ(mixer_group_for_start(ch, true),  (int)MIXER_GROUP_NONE);
        CHECK_EQ(mixer_group_for_start(ch, false), (int)MIXER_GROUP_NONE);
    }
}

static void test_channel_byte_is_linear()
{
    // Per-channel bytes (chip mixing levels, sample volumes) are linear: v/255.
    CHECK_FEQ(VolumeByteToLinear(255), 1.0f);        // bit-exact unity
    CHECK_FEQ(VolumeByteToLinear(0),   0.0f);        // exactly silent
    CHECK(near(VolumeByteToLinear(128), 128.0f / 255.0f, 0.00001f));
    CHECK(near(VolumeByteToLinear(64),  64.0f / 255.0f,  0.00001f));
    CHECK(near(VolumeByteToLinear(5),   5.0f / 255.0f,   0.00001f));
    CHECK_FEQ(VolumeByteToLinear(999), 1.0f);        // clamps
    CHECK_FEQ(VolumeByteToLinear(-5),  0.0f);
}

static void test_user_knob_is_squared_taper()
{
    // User-facing levels (master %, group knobs): gain = x*x.
    CHECK_FEQ(VolumeNormalizedToLinear(0.0f), 0.0f);   // exactly silent
    CHECK_FEQ(VolumeNormalizedToLinear(1.0f), 1.0f);   // bit-exact unity
    CHECK(near(VolumeNormalizedToLinear(0.5f), 0.25f, 0.00001f));
    CHECK(near(VolumeNormalizedToLinear(0.8f), 0.64f, 0.00001f));
    CHECK_FEQ(VolumePercentToLinear(0),   0.0f);
    CHECK_FEQ(VolumePercentToLinear(100), 1.0f);
    CHECK(near(VolumePercentToLinear(50), 0.25f, 0.00001f));
    CHECK(near(VolumePercentToLinear(80), 0.64f, 0.00001f));
    CHECK_FEQ(VolumeKnobByteToLinear(255), 1.0f);
    CHECK_FEQ(VolumeKnobByteToLinear(0),   0.0f);
    CHECK(near(VolumeKnobByteToLinear(128), (128.0f / 255.0f) * (128.0f / 255.0f), 0.00001f));
}

static void test_gain_full_group_is_identity()
{
    // Group byte 255 is bit-exact identity: the gain is the channel's linear value.
    CHECK_FEQ(mixer_group_channel_gain(255, 255), 1.0f);
    CHECK_FEQ(mixer_group_channel_gain(128, 255), VolumeByteToLinear(128));
    CHECK_FEQ(mixer_group_channel_gain(5,   255), VolumeByteToLinear(5));
}

static void test_gain_group_multiplies_through_curve()
{
    // Group byte 128: knob x = 128/255, squared = 0.25196. Channel is linear.
    const float k = (128.0f / 255.0f) * (128.0f / 255.0f);
    CHECK(near(mixer_group_channel_gain(255, 128), k, 0.00005f));
    CHECK(near(mixer_group_channel_gain(128, 128), (128.0f / 255.0f) * k, 0.00005f));
    // Not commutative any more: the channel is linear, the group is tapered.
    CHECK(near(mixer_group_channel_gain(200, 100),
               (200.0f / 255.0f) * (100.0f / 255.0f) * (100.0f / 255.0f), 0.00005f));
}

static void test_gain_group_zero_is_silent()
{
    // The squared taper reaches a hard zero.
    CHECK_FEQ(mixer_group_channel_gain(255, 0), 0.0f);
    CHECK_FEQ(mixer_group_channel_gain(0, 255), 0.0f);
}

static void test_gain_clamps_out_of_range_bytes()
{
    CHECK(near(mixer_group_channel_gain(999, 999), 1.0f, 0.0001f));
    CHECK(near(mixer_group_channel_gain(-5, 255), mixer_group_channel_gain(0, 255), 0.0001f));
}

static void test_driver_sample_volume_255_is_identity()
{
    CHECK_FEQ(mixer_group_channel_gain(200, 128, 255), mixer_group_channel_gain(200, 128));
    CHECK_FEQ(mixer_group_channel_gain(255, 255, 255), 1.0f);
}

static void test_driver_sample_volume_is_linear()
{
    // The driver's sample volume (MAME Samplesinterface, 0..255) is LINEAR,
    // not tapered: 64 -> 64/255, 204 -> 204/255.
    CHECK(near(mixer_group_channel_gain(255, 255, 64),  64.0f  / 255.0f, 0.00001f));
    CHECK(near(mixer_group_channel_gain(255, 255, 204), 204.0f / 255.0f, 0.00001f));
    CHECK(near(mixer_group_channel_gain(128, 255, 64),
               VolumeByteToLinear(128) * (64.0f / 255.0f), 0.00001f));
    // And it multiplies under the user's squared group knob.
    CHECK(near(mixer_group_channel_gain(200, 128, 64),
               (200.0f / 255.0f) * ((128.0f / 255.0f) * (128.0f / 255.0f)) * (64.0f / 255.0f),
               0.00005f));
}

static void test_driver_sample_volume_zero_is_silent_and_clamps()
{
    CHECK_FEQ(mixer_group_channel_gain(255, 255, 0), 0.0f);
    CHECK_FEQ(mixer_group_channel_gain(255, 255, -7), 0.0f);
    CHECK_FEQ(mixer_group_channel_gain(255, 255, 999), 1.0f);
}

static void run_all()
{
    test_group_for_start_tags_by_start_function();
    test_group_for_start_reserved_channels_are_untouched();
    test_channel_byte_is_linear();
    test_user_knob_is_squared_taper();
    test_gain_full_group_is_identity();
    test_gain_group_multiplies_through_curve();
    test_gain_group_zero_is_silent();
    test_gain_clamps_out_of_range_bytes();
    test_driver_sample_volume_255_is_identity();
    test_driver_sample_volume_is_linear();
    test_driver_sample_volume_zero_is_silent_and_clamps();
}

TEST_MAIN()
