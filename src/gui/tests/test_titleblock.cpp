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
	Transform viewport;
	std::vector<Box> rules;   // black boxes: the block's lines
	int strokes = 0;
	void setViewport(const Transform& t) override { viewport = t; }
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

// Circuits of several shapes: wide, very tall, very flat, square, a single gate.
const float SHAPES[][2] = { {136, 60}, {30, 300}, {300, 20}, {100, 100}, {6, 4} };

// A circuit cut into 10 x 10 cells, keeping every `step`th one.
std::vector<Box> cells(float w, float h, int step) {
	std::vector<Box> parts;
	for (int i = 0; i < 100; i += step)
		parts.push_back(Box(i % 10 * w / 10, i / 10 * h / 10, (i % 10 + 1) * w / 10, (i / 10 + 1) * h / 10));
	return parts;
}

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

TEST_CASE("the block takes no space when there is nothing to draw") {
	const ExportPlan bare = planExport(136, 60, cells(136, 60, 1), TitleBlock(), measure);
	CHECK(bare.block.empty());
	TitleBlock block = blockWith(1);
	CHECK_FALSE(planExport(136, 60, cells(136, 60, 1), block, measure).block.empty());
	block.setShown(TitleFieldId::Author, false);
	const ExportPlan hidden = planExport(136, 60, cells(136, 60, 1), block, measure);
	CHECK(hidden.block.empty());
	CHECK(hidden.height == bare.height);
}

TEST_CASE("longer notes make the block bigger, up to a point") {
	auto areaWith = [](const std::string& notes) {
		TitleBlock block;
		block.enabled = true;
		block.add(TitleFieldId::Notes, notes);
		const TitleBlockDrawing d = planExport(136, 60, cells(136, 60, 1), block, measure).drawing;
		return d.width * d.height;
	};
	const std::string sentence = "The carry out is wrong. ";
	std::string longer, longest;
	for (int i = 0; i < 20; i++) longer += sentence;
	for (int i = 0; i < 200; i++) longest += sentence;
	CHECK(areaWith(longer) > areaWith("Short"));
	CHECK(areaWith(longest) == doctest::Approx(areaWith(longer)));
}

TEST_CASE("the image is trimmed to a circuit that is as large as a page allows") {
	for (auto& shape : SHAPES) {
		CAPTURE(shape[0]);
		const ExportPlan plan = planExport(shape[0], shape[1], {}, TitleBlock(), measure);
		// The same margin on every side, and nothing else around the circuit.
		CHECK(plan.width - shape[0] * plan.scale == doctest::Approx(2 * plan.offX));
		CHECK(plan.height - shape[1] * plan.scale == doctest::Approx(2 * plan.offY));
		CHECK(plan.offX == plan.offY);
		const bool fillsPage = plan.width > 467 || plan.height > 647;
		CHECK((fillsPage || plan.scale == 24));   // 24: a lone gate stays gate sized
	}
}

TEST_CASE("the block, the circuit and the page never collide") {
	for (auto& shape : SHAPES) {
		for (int step = 1; step <= 5; step++) {
			for (int count = 1; count <= 12; count += 3) {
				CAPTURE(shape[0]);
				CAPTURE(step);
				CAPTURE(count);
				TitleBlock block = blockWith(count);
				const std::vector<Box> parts = cells(shape[0], shape[1], step);
				const ExportPlan plan = planExport(shape[0], shape[1], parts, block, measure);
				CHECK(plan.width <= 468.1f);
				CHECK(plan.height <= 648.1f);
				CHECK(plan.block.left >= 0);
				CHECK(plan.block.top >= 0);
				CHECK(plan.block.right <= plan.width + 0.01f);
				CHECK(plan.block.bottom <= plan.height + 0.01f);
				for (const Box& p : parts) {
					const Box drawn(p.left * plan.scale + plan.offX, p.top * plan.scale + plan.offY,
					                p.right * plan.scale + plan.offX, p.bottom * plan.scale + plan.offY);
					CHECK_FALSE(drawn.overlaps(plan.block));
					CHECK(drawn.left >= 0);
					CHECK(drawn.top >= 0);
					CHECK(drawn.right <= plan.width);
					CHECK(drawn.bottom <= plan.height);
				}
			}
		}
	}
}

TEST_CASE("the box uses a corner the circuit leaves empty") {
	// An upside-down L, with its bottom right open.
	const std::vector<Box> parts = { Box(0, 0, 100, 20), Box(0, 20, 20, 100) };
	const ExportPlan without = planExport(100, 100, parts, TitleBlock(), measure);
	const ExportPlan with = planExport(100, 100, parts, blockWith(4), measure);
	CHECK(with.scale == without.scale);
	CHECK(with.width == without.width);
	CHECK(with.height == without.height);
}

TEST_CASE("the corner box is no wider than its text needs") {
	TitleBlock block;
	block.enabled = true;
	block.add(TitleFieldId::Author, "Alan Smith");
	const TitleBlockDrawing d = planExport(136, 60, cells(136, 60, 1), block, measure).drawing;
	CHECK(d.width == doctest::Approx(10 * 7 + 6 + 0.5));   // the name, and padding
}

TEST_CASE("fields are always read in the order they were given") {
	const std::vector<std::string> names = { "E", "B", "A name", "D", "A", "C" };
	TitleBlock block = blockWith(0);
	for (const std::string& name : names) block.addCustom(name, std::string(name[0] % 4 * 5 + 1, 'x'));
	for (const auto& shape : SHAPES) {
		for (int step = 1; step < 12; step++) {
			std::vector<TitleText> labels;
			for (const TitleText& t : planExport(shape[0], shape[1], cells(shape[0], shape[1], step),
			                                     block, measure).drawing.texts)
				if (t.faint) labels.push_back(t);
			// As the eye goes: along a row, then down to the next.
			std::sort(labels.begin(), labels.end(), [](const TitleText& a, const TitleText& b) {
				return a.y != b.y ? a.y < b.y : a.x < b.x; });
			REQUIRE(labels.size() == names.size());
			for (std::size_t i = 0; i < names.size(); i++)
				CHECK(labels[i].text.substr(0, names[i].size()) == names[i]);
		}
	}
}

TEST_CASE("text stays inside the block, clear of its neighbours, at a readable size") {
	for (auto& shape : SHAPES) {
		for (int count = 1; count <= 12; count++) {
			CAPTURE(shape[0]);
			CAPTURE(count);
			TitleBlock block = blockWith(count);
			const TitleBlockDrawing d =
				planExport(shape[0], shape[1], cells(shape[0], shape[1], 1), block, measure).drawing;
			REQUIRE(d.texts.size() >= (std::size_t)count);
			for (const TitleText& a : d.texts) {
				const float right = a.x + measure(a.text.c_str(), a.height);
				CHECK_FALSE(a.text.empty());
				CHECK(a.height >= 5);   // points, on the page
				CHECK(a.x > 0);
				CHECK(right < d.width);
				CHECK(a.y > 0);
				CHECK(a.y + a.height < d.height);
				for (const TitleText& b : d.texts)
					if (&a != &b && a.y < b.y + b.height && b.y < a.y + a.height && b.x > a.x)
						CHECK(right < b.x);
			}
		}
	}
}

TEST_CASE("the block is drawn where the plan put it, right side up") {
	Transform toDevice;
	toDevice.a = toDevice.d = 4;
	const ExportPlan plan = planExport(136, 60, cells(136, 60, 1), blockWith(4), measure);
	RecordingScene scene;
	drawTitleBlock(scene, plan, toDevice);
	REQUIRE(scene.texts.size() == plan.drawing.texts.size());
	CHECK(scene.viewport.d == -4);   // text needs y to point up
	for (std::size_t i = 0; i < scene.texts.size(); i++) {
		const float x = scene.texts[i].at.x * scene.viewport.a + scene.viewport.e;
		const float y = scene.texts[i].at.y * scene.viewport.d + scene.viewport.f;
		CHECK(x == doctest::Approx((plan.block.left + plan.drawing.texts[i].x) * 4));
		CHECK(y == doctest::Approx((plan.block.top + plan.drawing.texts[i].y) * 4));
	}
}

TEST_CASE("lines are equally thin on the page at every resolution") {
	const ExportPlan plan = planExport(136, 60, cells(136, 60, 1), blockWith(4), measure);
	for (float resolution : { 2.0f, 4.0f, 6.0f }) {
		Transform toDevice;
		toDevice.a = toDevice.d = resolution;
		RecordingScene scene;
		drawTitleBlock(scene, plan, toDevice);
		CHECK(scene.strokes == 0);   // a stroke would grow with the resolution
		REQUIRE_FALSE(scene.rules.empty());
		for (const Box& r : scene.rules)
			CHECK(std::min(r.right - r.left, r.bottom - r.top) == doctest::Approx(0.75f).epsilon(0.01));
	}
}
