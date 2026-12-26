#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <cstring>

#include "render/TitleBlock.h"

using namespace cl::render;

namespace {

// Every byte is as wide as the text is tall: easy to work out by hand.
float measure(const char* utf8, float pixelHeight) {
	return std::strlen(utf8) * pixelHeight;
}

struct RecordingScene : Scene {
	struct Text { Point at; std::string text; float height; };
	std::vector<Text> texts;
	void setViewport(const Transform&) override {}
	void pushTransform(const Transform&) override {}
	void popTransform() override {}
	void lines(const Point*, std::size_t, const Stroke&) override {}
	void polyline(const Point*, std::size_t, const Stroke&, bool) override {}
	void fillPolygon(const Point*, std::size_t, const Color&) override {}
	void fillCircle(Point, float, const Color&) override {}
	void strokeCircle(Point, float, const Stroke&) override {}
	void fillRect(Point, Point, const Color&) override {}
	void text(Point at, const char* utf8, float h, const Color&) override {
		texts.push_back({at, utf8, h});
	}
};

TitleBlock blockWith(int count) {
	TitleBlock block;
	block.enabled = true;
	for (int i = 0; i < count; i++) block.add(TitleFieldId::Date, "Label", "A fairly long value");
	return block;
}

}  // namespace

TEST_CASE("blank and hidden fields are left out") {
	TitleBlock block;
	block.enabled = true;
	block.add(TitleFieldId::Date, "Date", "2026-12-25");
	block.add(TitleFieldId::FileName, "File", "");
	block.add(TitleFieldId::Page, "Page", "1 of 2");
	REQUIRE(block.visibleFields().size() == 2);

	block.setShown(TitleFieldId::Date, false);
	REQUIRE(block.visibleFields().size() == 1);
	CHECK(block.visibleFields()[0].id == TitleFieldId::Page);

	block.setShown(TitleFieldId::Date, true);
	CHECK(block.visibleFields().size() == 2);
}

TEST_CASE("the strip takes no space when there is nothing to draw") {
	TitleBlock block = blockWith(1);
	CHECK(titleBlockHeight(block, 1000) == doctest::Approx(140));
	block.setShown(TitleFieldId::Date, false);
	CHECK(titleBlockHeight(block, 1000) == 0);
	block.setShown(TitleFieldId::Date, true);
	block.enabled = false;
	CHECK(titleBlockHeight(block, 1000) == 0);
}

TEST_CASE("long text is cut short, on a whole character") {
	CHECK(fitText("short", 1, 10, measure) == "short");
	CHECK(fitText("much too long", 1, 8, measure) == "much ...");
	CHECK(fitText("abc\xC3\xA9\xC3\xA9\xC3\xA9", 1, 7, measure) == "abc...");
	CHECK(fitText("anything", 1, 2, measure) == "");
}

TEST_CASE("all text stays inside the strip, clear of its neighbours") {
	const int sizes[][2] = { {2576, 1342}, {600, 1400}, {3000, 500} };
	for (auto& size : sizes) {
		for (int count = 1; count <= 12; count++) {
			CAPTURE(size[0]);
			CAPTURE(count);
			const TitleBlock block = blockWith(count);
			RecordingScene scene;
			drawTitleBlock(scene, block, size[0], size[1], measure);
			REQUIRE(scene.texts.size() == (std::size_t)count * 2);
			const float stripH = titleBlockHeight(block, size[1]);
			for (std::size_t i = 0; i < scene.texts.size(); i++) {
				const auto& a = scene.texts[i];
				const float right = a.at.x + measure(a.text.c_str(), a.height);
				CHECK(a.at.x >= 0);
				CHECK(right <= size[0]);
				CHECK(a.at.y <= stripH);
				CHECK(a.at.y - a.height >= 0);
				for (std::size_t j = 0; j < scene.texts.size(); j++) {
					const auto& b = scene.texts[j];
					if (b.at.y == a.at.y && b.at.x > a.at.x) CHECK(right < b.at.x);
				}
			}
		}
	}
}
