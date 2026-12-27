#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <algorithm>
#include <cstring>
#include <set>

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
	std::vector<Box> rules;   // black boxes: the block's lines
	int strokes = 0;
	void setViewport(const Transform&) override {}
	void pushTransform(const Transform&) override {}
	void popTransform() override {}
	void lines(const Point*, std::size_t, const Stroke&) override { strokes++; }
	void polyline(const Point*, std::size_t, const Stroke&, bool) override { strokes++; }
	void fillPolygon(const Point*, std::size_t, const Color&) override {}
	void fillCircle(Point, float, const Color&) override {}
	void strokeCircle(Point, float, const Stroke&) override {}
	void fillRect(Point lo, Point hi, const Color& c) override {
		if (c.r == 0) rules.push_back(Box(lo.x, lo.y, hi.x, hi.y));
	}
	void text(Point at, const char* utf8, float h, const Color&) override {
		texts.push_back({at, utf8, h});
	}
};

const TitleBlockLayout LAYOUTS[] = { TitleBlockLayout::Corner, TitleBlockLayout::Banner };
const int SIZES[][2] = { {2576, 1342}, {600, 1400}, {3000, 500} };

TitleBlock blockWith(int count) {
	TitleBlock block;
	block.enabled = true;
	const std::vector<TitleFieldInfo>& infos = titleFieldInfos();
	for (int i = 0; i < count; i++) block.add(infos[i % infos.size()].id, "A fairly long value");
	return block;
}

}  // namespace

TEST_CASE("every field is described once, under its own name") {
	std::set<TitleFieldId> ids;
	std::set<std::string> keys;
	for (const TitleFieldInfo& info : titleFieldInfos()) {
		CHECK(ids.insert(info.id).second);
		CHECK(keys.insert(info.key).second);
		CHECK(&titleFieldInfo(info.id) == &info);
	}
	CHECK(ids.size() == (std::size_t)TitleFieldId::FileFormat + 1);   // FileFormat is the last
}

TEST_CASE("blank and hidden fields are left out") {
	TitleBlock block;
	block.enabled = true;
	block.add(TitleFieldId::Date, "2026-12-25");
	block.add(TitleFieldId::FileName, "");
	block.add(TitleFieldId::Page, "1 of 2");
	REQUIRE(block.visibleFields().size() == 2);

	block.setShown(TitleFieldId::Date, false);
	REQUIRE(block.visibleFields().size() == 1);
	CHECK(block.visibleFields()[0].id == TitleFieldId::Page);

	block.setShown(TitleFieldId::Date, true);
	CHECK(block.visibleFields().size() == 2);
}

TEST_CASE("custom fields keep their own names and stay independent of built-in ones") {
	TitleBlock block;
	block.enabled = true;
	block.add(TitleFieldId::Author, "Ada");
	block.addCustom("Fork", "Quartz");
	block.addCustom("Course", "");
	block.setShown(TitleFieldId::Author, false);
	REQUIRE(block.visibleFields().size() == 1);
	CHECK(block.visibleFields()[0].label == "Fork");
	CHECK(block.visibleFields()[0].value == "Quartz");
}

TEST_CASE("the block takes no space when there is nothing to draw") {
	for (TitleBlockLayout layout : LAYOUTS) {
		TitleBlock block = blockWith(1);
		block.layout = layout;
		CHECK_FALSE(titleBlockBox(block, 2000, 1000, measure).empty());
		block.setShown(TitleFieldId::Author, false);
		CHECK(titleBlockBox(block, 2000, 1000, measure).empty());
		block.setShown(TitleFieldId::Author, true);
		block.enabled = false;
		CHECK(titleBlockBox(block, 2000, 1000, measure).empty());
	}
}

TEST_CASE("long text is cut short, on a whole character") {
	CHECK(fitText("short", 1, 10, measure) == "short");
	CHECK(fitText("much too long", 1, 8, measure) == "much ...");
	CHECK(fitText("abc\xC3\xA9\xC3\xA9\xC3\xA9", 1, 7, measure) == "abc...");
	CHECK(fitText("anything", 1, 2, measure) == "");
}

TEST_CASE("notes wrap between words and give up after the last line") {
	typedef std::vector<std::string> Lines;
	CHECK(wrapText("one two three", 1, 20, 3, measure) == Lines{"one two three"});
	CHECK(wrapText("one two three", 1, 7, 3, measure) == Lines{"one two", "three"});
	CHECK(wrapText("one\ntwo  three\n", 1, 5, 3, measure) == Lines{"one", "two", "three"});
	CHECK(wrapText("one two three four", 1, 5, 2, measure) == Lines{"one", "tw..."});
	CHECK(wrapText("abcdefgh", 1, 3, 3, measure) == Lines{"abc", "def", "gh"});
	CHECK(wrapText("ab\xC3\xA9\xC3\xA9", 1, 3, 9, measure) == Lines{"ab", "\xC3\xA9", "\xC3\xA9"});
	CHECK(wrapText("   ", 1, 5, 3, measure).empty());
}

TEST_CASE("longer notes make the block taller, up to a point") {
	auto heightWith = [](const std::string& notes) {
		TitleBlock block;
		block.enabled = true;
		block.add(TitleFieldId::Notes, notes);
		const Box box = titleBlockBox(block, 2000, 1500, measure);
		return box.bottom - box.top;
	};
	const std::string sentence = "The carry out is wrong. ";
	CHECK(heightWith(sentence + sentence) > heightWith("Short"));
	std::string longer, longest;
	for (int i = 0; i < 20; i++) longer += sentence;
	for (int i = 0; i < 200; i++) longest += sentence;
	CHECK(heightWith(longest) == heightWith(longer));
}

TEST_CASE("text stays inside the block, clear of its neighbours") {
	for (TitleBlockLayout layout : LAYOUTS) {
		for (auto& size : SIZES) {
			for (int count = 1; count <= 12; count++) {
				CAPTURE(size[0]);
				CAPTURE(count);
				TitleBlock block = blockWith(count);
				block.layout = layout;
				RecordingScene scene;
				drawTitleBlock(scene, block, size[0], size[1], measure);
				REQUIRE(scene.texts.size() >= (std::size_t)count * 2);   // more if notes wrap
				const Box box = titleBlockBox(block, size[0], size[1], measure);
				CHECK(box.left >= 0);
				CHECK(box.top > 0);
				for (const auto& a : scene.texts) {
					const float right = a.at.x + measure(a.text.c_str(), a.height);
					CHECK(a.at.x > box.left);
					CHECK(right < box.right);
					CHECK(size[1] - a.at.y > box.top);
					CHECK(size[1] - a.at.y + a.height < box.bottom);
					for (const auto& b : scene.texts)
						if (b.at.y == a.at.y && b.at.x > a.at.x) CHECK(right < b.at.x);
				}
			}
		}
	}
}

TEST_CASE("text is readable once the image fills a page, whatever the window") {
	const int windows[][2] = { {2576, 1342}, {1600, 1000}, {800, 600}, {700, 700}, {600, 1000} };
	for (TitleBlockLayout layout : LAYOUTS) {
		for (auto& window : windows) {
			for (int resolution : { 1, 4, 6 }) {
				CAPTURE(window[0]);
				CAPTURE(resolution);
				const int w = window[0] * resolution, h = window[1] * resolution;
				TitleBlock block = blockWith(8);
				block.layout = layout;
				RecordingScene scene;
				drawTitleBlock(scene, block, w, h, measure);
				// A Letter page inside its margins is 468 x 648 points.
				const float pointsPerPixel = std::min(468.0f / w, 648.0f / h);
				for (const auto& t : scene.texts) CHECK(t.height * pointsPerPixel > 4.9f);
			}
		}
	}
}

TEST_CASE("lines are equally thin on the page at every resolution") {
	for (TitleBlockLayout layout : LAYOUTS) {
		for (int resolution : { 2, 4, 6 }) {
			CAPTURE(resolution);
			const int w = 1000 * resolution, h = 700 * resolution;
			TitleBlock block = blockWith(4);
			block.layout = layout;
			RecordingScene scene;
			drawTitleBlock(scene, block, w, h, measure);
			CHECK(scene.strokes == 0);   // a stroke would grow with the resolution
			REQUIRE_FALSE(scene.rules.empty());
			for (const Box& r : scene.rules) {
				const float width = std::min(r.right - r.left, r.bottom - r.top);
				CHECK(width * 468.0f / w == doctest::Approx(0.75f).epsilon(0.01));
			}
		}
	}
}

TEST_CASE("a circuit that leaves the corner empty keeps its full size") {
	const Box corner = titleBlockBox(blockWith(4), 2000, 1000, measure);
	const std::vector<Box> parts = { Box(0, 0, 200, 40), Box(0, 40, 40, 100) };   // an upside-down L
	const CircuitFit without = fitCircuit(200, 100, parts, Box(), 2000, 1000);
	const CircuitFit with = fitCircuit(200, 100, parts, corner, 2000, 1000);
	CHECK(with.scale == without.scale);
	CHECK(with.offX == without.offX);
}

TEST_CASE("a circuit already clear of the corner stays centered") {
	// Tall, so it is just as large beside the box; it should still not be moved there.
	const Box corner = titleBlockBox(blockWith(4), 2000, 1000, measure);
	const std::vector<Box> parts = { Box(0, 0, 10, 100) };
	const CircuitFit without = fitCircuit(10, 100, parts, Box(), 2000, 1000);
	const CircuitFit with = fitCircuit(10, 100, parts, corner, 2000, 1000);
	REQUIRE(without.offX + 10 * without.scale < corner.left);
	CHECK(with.scale == without.scale);
	CHECK(with.offX == without.offX);
}

TEST_CASE("no part of a circuit ever touches the block") {
	// Circuits of several shapes, each filled solid and as a scatter of parts.
	const float shapes[][2] = { {200, 100}, {30, 300}, {300, 20}, {100, 100}, {1, 1} };
	for (TitleBlockLayout layout : LAYOUTS) {
		for (auto& size : SIZES) {
			for (auto& shape : shapes) {
				for (int step = 1; step <= 5; step++) {
					TitleBlock block = blockWith(8);
					block.layout = layout;
					const Box box = titleBlockBox(block, size[0], size[1], measure);
					std::vector<Box> parts;
					const float w = shape[0] / 10, h = shape[1] / 10;
					for (int i = 0; i < 100; i += step)
						parts.push_back(Box(i % 10 * w, i / 10 * h, (i % 10 + 1) * w, (i / 10 + 1) * h));
					const CircuitFit fit = fitCircuit(shape[0], shape[1], parts, box, size[0], size[1]);
					CAPTURE(size[0]);
					CAPTURE(shape[0]);
					CAPTURE(step);
					CHECK(fit.scale > 0);
					for (const Box& p : parts) {
						const Box drawn(p.left * fit.scale + fit.offX, p.top * fit.scale + fit.offY,
						                p.right * fit.scale + fit.offX, p.bottom * fit.scale + fit.offY);
						CHECK_FALSE(drawn.overlaps(box));
						CHECK(drawn.left >= 0);
						CHECK(drawn.top >= 0);
						CHECK(drawn.right <= size[0]);
						CHECK(drawn.bottom <= size[1]);
					}
				}
			}
		}
	}
}
