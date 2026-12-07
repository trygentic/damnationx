#include <gtest/gtest.h>

#include <algorithm>
#include <string>

#include "usage_graphics.hpp"

namespace devilution::usage_metrics {
namespace {

TEST(UsageGraphicsTest, PlainTextKeepsOnlyAllowedCharacters)
{
	EXPECT_EQ(PlainText("NVIDIA GeForce RTX 3070/PCIe/SSE2", MaxGpuText), "NVIDIA GeForce RTX 3070/PCIe/SSE2");
	EXPECT_EQ(PlainText("ANGLE (Apple, ANGLE Metal Renderer: Apple M2)", MaxGpuText), "ANGLE (Apple ANGLE Metal Renderer Apple M2)");
	EXPECT_EQ(PlainText("  two   spaces \"quoted\"\\ \n", MaxGpuText), "two spaces quoted");
	EXPECT_EQ(PlainText("Radeon\xE2\x84\xA2 <script>", MaxGpuText), "Radeon script");
	EXPECT_EQ(PlainText("", MaxGpuText), "");
	EXPECT_EQ(PlainText(std::string(100, 'x'), MaxGpuText), std::string(MaxGpuText, 'x'));
	// Cut at the limit, then no trailing space.
	EXPECT_EQ(PlainText("abc def", 4), "abc");
}

TEST(UsageGraphicsTest, ApiTokenIsLowerCaseAndBounded)
{
	EXPECT_EQ(ApiToken("Metal"), "metal");
	EXPECT_EQ(ApiToken("direct3d11"), "direct3d11");
	EXPECT_EQ(ApiToken("BrowserWebGpu"), "browserwebgpu");
	EXPECT_EQ(ApiToken("open gl-es"), "opengles");
	EXPECT_EQ(ApiToken(""), "unknown");
	EXPECT_EQ(ApiToken("{}"), "unknown");
	EXPECT_EQ(ApiToken(std::string(40, 'a')).size(), MaxGpuApi);
}

TEST(UsageGraphicsTest, GpuVendor)
{
	EXPECT_EQ(GpuVendorFromId(0x10DE), "nvidia");
	EXPECT_EQ(GpuVendorFromId(0x1002), "amd");
	EXPECT_EQ(GpuVendorFromId(0x8086), "intel");
	EXPECT_FALSE(GpuVendorFromId(0).has_value());
	EXPECT_EQ(GpuVendorFromName("Apple M2 Pro"), "apple");
	EXPECT_EQ(GpuVendorFromName("NVIDIA GeForce RTX 3070/PCIe/SSE2"), "nvidia");
	EXPECT_EQ(GpuVendorFromName("AMD Radeon(TM) Graphics"), "amd");
	EXPECT_EQ(GpuVendorFromName("Intel(R) UHD Graphics 630"), "intel");
	EXPECT_EQ(GpuVendorFromName("Adreno (TM) 740"), "qualcomm");
	EXPECT_EQ(GpuVendorFromName("Mali-G78"), "arm");
	EXPECT_EQ(GpuVendorFromName("llvmpipe (LLVM 15.0.7 256 bits)"), "software");
	EXPECT_EQ(GpuVendorFromName("Some GPU"), "other");
	EXPECT_EQ(GpuVendorFromName(""), "unknown");
}

TEST(UsageGraphicsTest, JsonHasEveryFieldInOrder)
{
	EXPECT_EQ(ToJson(GraphicsSnapshot {}),
	    R"({"runtime":"classic","renderer":"classic_2d","hdGraphics":false,"warrior3d":false,"rogue3d":false,)"
	    R"("sorcerer3d":false,"hdPack":false,"hdPackVersion":"","d2rEnvironment":false,"d2rUi":false,"d2rPortal":false,)"
	    R"("d2rModels":false,"d2rSounds":"off","windowWidth":0,"windowHeight":0,"drawableWidth":0,"drawableHeight":0,)"
	    R"("displayWidth":0,"displayHeight":0,"refreshHz":0,"fullscreen":false,"frameLimit":"none","upscale":"off",)"
	    R"("renderScale":100,"integerScaling":false,"fitToScreen":false,"rayTracing":"off","gpuApi":"unknown",)"
	    R"("gpuVendor":"unknown","gpuName":"","gpuDriver":""})");
}

TEST(UsageGraphicsTest, JsonBoundsEveryValue)
{
	GraphicsSnapshot s;
	s.windowWidth = 60000;
	s.refreshHz = 5000;
	s.renderScale = 0;
	s.gpuApi = "Vulkan \"1.3\"";
	s.gpuName = std::string(200, 'g') + "\"}";
	s.gpuDriver = "a\"b\\c";
	s.hdPackVersion = "20261018-with-a-long-tail";
	const std::string json = ToJson(s);
	EXPECT_NE(json.find(R"("windowWidth":16384,)"), std::string::npos) << json;
	EXPECT_NE(json.find(R"("refreshHz":1000,)"), std::string::npos) << json;
	EXPECT_NE(json.find(R"("renderScale":1,)"), std::string::npos) << json;
	EXPECT_NE(json.find(R"("gpuApi":"vulkan13",)"), std::string::npos) << json;
	EXPECT_NE(json.find(R"("gpuName":")" + std::string(MaxGpuText, 'g') + R"(",)"), std::string::npos) << json;
	EXPECT_NE(json.find(R"("gpuDriver":"abc")"), std::string::npos) << json;
	EXPECT_NE(json.find(R"("hdPackVersion":"20261018-with-a-")"), std::string::npos) << json;
	// No text can open or close a string or an object.
	EXPECT_EQ(std::count(json.begin(), json.end(), '"') % 2, 0);
	EXPECT_EQ(std::count(json.begin(), json.end(), '{'), 1);
	EXPECT_EQ(std::count(json.begin(), json.end(), '\\'), 0);
}

TEST(UsageGraphicsTest, HostFactsSetOnlyAllowListedFields)
{
	GraphicsSnapshot s;
	ApplyHostFacts(s,
	    "windowWidth=1280\nwindowHeight=800\ndrawableWidth=2560\ndrawableHeight=1600\ndisplayWidth=3024\n"
	    "displayHeight=1964\nrefreshHz=120\nfullscreen=1\nframeLimit=vsync\nupscale=fsr\nrenderScale=67\n"
	    "rayTracing=high\nd2rEnvironment=1\nd2rUi=0\nd2rPortal=1\nd2rModels=1\nintegerScaling=1\n"
	    "hdPackVersion=20261018\ngpuApi=Metal\ngpuName=Apple M2 Pro\ngpuDriver=\n");
	EXPECT_EQ(s.windowWidth, 1280);
	EXPECT_EQ(s.drawableHeight, 1600);
	EXPECT_EQ(s.displayWidth, 3024);
	EXPECT_EQ(s.refreshHz, 120);
	EXPECT_TRUE(s.fullscreen);
	EXPECT_EQ(s.frameLimit, "vsync");
	EXPECT_EQ(s.upscale, "fsr");
	EXPECT_EQ(s.renderScale, 67);
	EXPECT_EQ(s.rayTracing, "high");
	EXPECT_TRUE(s.d2rEnvironment && s.d2rPortal && s.d2rModels && s.integerScaling);
	EXPECT_FALSE(s.d2rUi);
	EXPECT_EQ(s.hdPackVersion, "20261018");
	EXPECT_EQ(s.gpuApi, "metal");
	EXPECT_EQ(s.gpuName, "Apple M2 Pro");
	EXPECT_EQ(s.gpuVendor, "apple");

	GraphicsSnapshot bad;
	ApplyHostFacts(bad,
	    "windowWidth=99999\nrefreshHz=-1\nfullscreen=yes\nframeLimit=fast\nupscale=nearest\nrenderScale=0\n"
	    "rayTracing=extreme\nrenderer=world_3d\nruntime=other\nhdGraphics=1\nheroName=Ritz\nnot a fact\n"
	    "gpuName=Radeon \"quoted\"\ngpuVendorId=4318\n");
	EXPECT_EQ(bad.windowWidth, 0);
	EXPECT_EQ(bad.refreshHz, 0);
	EXPECT_FALSE(bad.fullscreen);
	EXPECT_EQ(bad.frameLimit, "none");
	EXPECT_EQ(bad.upscale, "off"); // classic scaling values are the game's own, never the host's
	EXPECT_EQ(bad.renderScale, 100);
	EXPECT_EQ(bad.rayTracing, "off");
	EXPECT_EQ(bad.renderer, "classic_2d");
	EXPECT_EQ(bad.runtime, "classic");
	EXPECT_FALSE(bad.hdGraphics);
	EXPECT_EQ(bad.gpuName, "Radeon quoted");
	EXPECT_EQ(bad.gpuVendor, "nvidia") << "a PCI vendor id wins over the name";
}

TEST(UsageGraphicsTest, HostFactsReadAtMostThirtyTwoLines)
{
	std::string facts;
	for (int i = 0; i < 32; ++i)
		facts += "unknownKey=1\n";
	facts += "windowWidth=640\n";
	GraphicsSnapshot s;
	ApplyHostFacts(s, facts);
	EXPECT_EQ(s.windowWidth, 0);
	ApplyHostFacts(s, "windowWidth=640");
	EXPECT_EQ(s.windowWidth, 640);
}

TEST(UsageGraphicsTest, DebounceSendsAChangeOnceItHolds)
{
	GraphicsDebounce debounce;
	debounce.Start("a");
	EXPECT_FALSE(debounce.Update("a", 1000).has_value());
	// A change, then another before it held: the timer restarts with the newer one.
	EXPECT_FALSE(debounce.Update("b", 2000).has_value());
	EXPECT_FALSE(debounce.Update("c", 3000).has_value());
	EXPECT_FALSE(debounce.Update("c", 3000 + GraphicsDebounceMs - 1).has_value());
	const auto change = debounce.Update("c", 3000 + GraphicsDebounceMs);
	ASSERT_TRUE(change.has_value());
	EXPECT_EQ(change->json, "c");
	EXPECT_EQ(change->t, 3000) << "the event is dated when the change happened";
	EXPECT_FALSE(debounce.Update("c", 20000).has_value());
	// Changed and back again before it held: nothing.
	EXPECT_FALSE(debounce.Update("d", 21000).has_value());
	EXPECT_FALSE(debounce.Update("c", 22000).has_value());
	EXPECT_FALSE(debounce.Update("c", 40000).has_value());
}

} // namespace
} // namespace devilution::usage_metrics
