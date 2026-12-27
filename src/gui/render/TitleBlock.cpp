#include "render/TitleBlock.h"

#include <algorithm>

namespace cl {
namespace render {

// Sizes in points, 1/72 of an inch, on a Letter page the image fills: that is how
// these images are read, pasted into a document or printed.
static const float LABEL_HEIGHT = 5.0f;
static const float VALUE_HEIGHT = 7.0f;
static const float LINE_GAP = 2.0f;
static const float CORNER_PADDING = 3.0f;    // around the text in each cell
static const float EDGE_GAP = 4.0f;          // between the corner box and the image's edge
static const float CLEARANCE = 5.0f;         // between the block and the circuit
static const float MARGIN = 6.0f;            // between the circuit and the image's edge
static const float RULE_WIDTH = 0.75f;       // the lines around and between the fields

// The corner box is as narrow as its text allows, up to about half a page.
static const float MAX_CORNER_WIDTH = 240.0f;

// The page inside one inch margins, in points: the most an image may take.
static const float PAGE_WIDTH = 468.0f;
static const float PAGE_HEIGHT = 648.0f;

// The most points per grid square, so a lone gate does not fill a page.
static const float MAX_CIRCUIT_SCALE = 24.0f;

// Notes and custom fields may run to this many lines; the others get one.
static const std::size_t MAX_LINES = 3;

const std::vector<TitleFieldInfo>& titleFieldInfos() {
	static const std::vector<TitleFieldInfo> infos = {
		{ TitleFieldId::Author, "Author", "Author(s)", "Who made the circuit", true },
		{ TitleFieldId::Status, "Status", "Status", "Working, not working or not tested", true },
		{ TitleFieldId::Notes, "Notes", "Notes", "Anything worth knowing, up to three lines", true },
		{ TitleFieldId::FileName, "FileName", "File Name", "The .cdl file it came from", true },
		{ TitleFieldId::Page, "Page", "Page", "Which tab it is, when there are several", true },
		{ TitleFieldId::Date, "Date", "Date", "When it was exported", true },
		{ TitleFieldId::AppVersion, "AppVersion", "CedarLogic Version", "The version of this program", true },
		{ TitleFieldId::FileFormat, "FileFormat", "File Format", "The kind of .cdl file: v1, v2 or v3", true },
	};
	return infos;
}

const TitleFieldInfo& titleFieldInfo(TitleFieldId id) {
	for (const TitleFieldInfo& info : titleFieldInfos())
		if (info.id == id) return info;
	return titleFieldInfos().front();   // only for Custom, which has no info to give
}

const std::vector<TitleBlockPlaceInfo>& titleBlockPlaces() {
	static const std::vector<TitleBlockPlaceInfo> places = {
		{ TitleBlockPlace::Auto, "auto", "Automatic" },
		{ TitleBlockPlace::TopLeft, "top-left", "Top left" },
		{ TitleBlockPlace::TopRight, "top-right", "Top right" },
		{ TitleBlockPlace::BottomLeft, "bottom-left", "Bottom left" },
		{ TitleBlockPlace::BottomRight, "bottom-right", "Bottom right" },
	};
	return places;
}

void TitleBlock::setShown(TitleFieldId id, bool shown) {
	for (TitleField& field : fields)
		if (field.id == id) field.shown = shown;
}

std::vector<TitleField> TitleBlock::visibleFields() const {
	std::vector<TitleField> visible;
	for (const TitleField& field : fields)
		if (field.shown && !field.value.empty()) visible.push_back(field);
	return visible;
}

std::string fitText(const std::string& text, float pixelHeight, float maxWidth,
                    MeasureText measure) {
	if (measure(text.c_str(), pixelHeight) <= maxWidth) return text;
	std::string cut = text;
	while (!cut.empty()) {
		// One whole character: in UTF-8 every byte after a character's first looks
		// like 10xxxxxx, and half a character would draw as garbage.
		while (cut.size() > 1 && ((unsigned char)cut.back() & 0xC0) == 0x80) cut.pop_back();
		cut.pop_back();
		const std::string shortened = cut + "...";
		if (measure(shortened.c_str(), pixelHeight) <= maxWidth) return shortened;
	}
	return "";
}

std::vector<std::string> wrapText(const std::string& text, float pixelHeight, float maxWidth,
                                  std::size_t maxLines, MeasureText measure) {
	// Line breaks and runs of spaces all become one space.
	std::string rest;
	for (char c : text) {
		const bool space = c == ' ' || c == '\n' || c == '\r' || c == '\t';
		if (!space) rest += c;
		else if (!rest.empty() && rest.back() != ' ') rest += ' ';
	}
	if (!rest.empty() && rest.back() == ' ') rest.pop_back();

	std::vector<std::string> lines;
	while (true) {
		rest.erase(0, rest.find_first_not_of(' '));
		if (rest.empty()) return lines;
		if (lines.size() + 1 == maxLines || measure(rest.c_str(), pixelHeight) <= maxWidth) {
			lines.push_back(fitText(rest, pixelHeight, maxWidth, measure));
			return lines;
		}
		// The most whole words that fit, or as much as fits of a word too long for a line.
		std::size_t words = 0, characters = 0;
		for (std::size_t end = 1; end <= rest.size(); end++) {
			if (end < rest.size() && ((unsigned char)rest[end] & 0xC0) == 0x80) continue;
			if (measure(rest.substr(0, end).c_str(), pixelHeight) > maxWidth) break;
			characters = end;
			if (end == rest.size() || rest[end] == ' ') words = end;
		}
		const std::size_t cut = words > 0 ? words : characters;
		if (cut == 0) return lines;   // not even one character fits
		lines.push_back(rest.substr(0, cut));
		rest.erase(0, cut);
	}
}

static bool wraps(TitleFieldId id) {
	return id == TitleFieldId::Notes || id == TitleFieldId::Custom;
}

// The width of the cell a field would like: its text on one line, and the padding.
static float naturalWidth(const TitleField& field, MeasureText measure) {
	return 2 * CORNER_PADDING + std::max(measure(field.label.c_str(), LABEL_HEIGHT),
	                                     measure(field.value.c_str(), VALUE_HEIGHT)) + 0.5f;
}

// The corner box no wider than maxWidth: rows of cells, each as wide as its text. A
// row's leftover width is shared by its cells.
static TitleBlockDrawing drawCorner(const std::vector<TitleField>& fields, float maxWidth,
                                    MeasureText measure) {
	struct Row { std::size_t begin, end; float used; };
	std::vector<Row> rows;
	std::vector<float> widths;
	TitleBlockDrawing out;
	for (std::size_t i = 0; i < fields.size(); i++) {
		widths.push_back(std::min(naturalWidth(fields[i], measure), maxWidth));
		if (rows.empty() || rows.back().used + widths[i] > maxWidth) rows.push_back({ i, i, 0 });
		rows.back().end = i + 1;
		rows.back().used += widths[i];
		out.width = std::max(out.width, rows.back().used);
	}

	for (const Row& row : rows) {
		const float top = out.height;
		const float extra = (out.width - row.used) / (row.end - row.begin);
		std::size_t mostLines = 1;
		float left = 0;
		std::vector<float> sides;
		for (std::size_t i = row.begin; i < row.end; i++) {
			const float cellW = widths[i] + extra;
			const float textW = cellW - 2 * CORNER_PADDING;
			const float x = left + CORNER_PADDING;
			float y = top + CORNER_PADDING;
			out.texts.push_back({ x, y, fitText(fields[i].label, LABEL_HEIGHT, textW, measure),
			                      LABEL_HEIGHT, true });
			y += LABEL_HEIGHT + LINE_GAP;
			const std::size_t limit = wraps(fields[i].id) ? MAX_LINES : 1;
			const std::vector<std::string> lines =
				wrapText(fields[i].value, VALUE_HEIGHT, textW, limit, measure);
			if (wrapText(fields[i].value, VALUE_HEIGHT, textW, limit + 1, measure).size() > limit)
				out.complete = false;
			for (const std::string& line : lines) {
				out.texts.push_back({ x, y, line, VALUE_HEIGHT, false });
				y += VALUE_HEIGHT + LINE_GAP;
			}
			mostLines = std::max(mostLines, lines.size());
			if (i > row.begin) sides.push_back(left);
			left += cellW;
		}
		out.height += 2 * CORNER_PADDING + LABEL_HEIGHT + mostLines * (LINE_GAP + VALUE_HEIGHT);
		out.rules.push_back(TitleRule(Point(0, top), Point(out.width, top)));
		for (float x : sides) out.rules.push_back(TitleRule(Point(x, top), Point(x, out.height)));
	}
	out.rules.push_back(TitleRule(Point(0, out.height), Point(out.width, out.height)));
	out.rules.push_back(TitleRule(Point(0, 0), Point(0, out.height)));
	out.rules.push_back(TitleRule(Point(out.width, 0), Point(out.width, out.height)));
	return out;
}

// Every useful shape for the corner box, from wide and flat to narrow and tall.
static std::vector<TitleBlockDrawing> cornerShapes(const std::vector<TitleField>& fields,
                                                   MeasureText measure) {
	// Only a field that can wrap may be squeezed; the rest stay on their one line.
	float narrowest = 0;
	for (const TitleField& field : fields)
		if (!wraps(field.id)) narrowest = std::max(narrowest, naturalWidth(field, measure));
	narrowest = std::min(std::max(narrowest, 60.0f), MAX_CORNER_WIDTH);

	std::vector<TitleBlockDrawing> shapes;
	for (float width = MAX_CORNER_WIDTH; width >= narrowest; width -= 6.0f) {
		const TitleBlockDrawing shape = drawCorner(fields, width, measure);
		// Saving space is no reason to cut a note short: stop where that starts. If even
		// the widest box has to, it shows the most.
		if (!shapes.empty() && !shape.complete) break;
		// Narrower without being taller replaces the last one.
		if (!shapes.empty() && shape.height <= shapes.back().height) shapes.back() = shape;
		else shapes.push_back(shape);
	}
	return shapes;
}

// The circuit at `scale`, in an image just big enough for it and its margins.
static ExportPlan trimmed(float circuitW, float circuitH, float scale) {
	ExportPlan plan;
	plan.scale = scale;
	plan.offX = plan.offY = MARGIN;
	plan.width = circuitW * scale + 2 * MARGIN;
	plan.height = circuitH * scale + 2 * MARGIN;
	return plan;
}

// Put a box in the bottom right corner, making the image taller only as far as the
// parts of the circuit above the box need.
static ExportPlan withBoxBelow(ExportPlan plan, const std::vector<Box>& parts, float boxW, float boxH) {
	const float width = std::max(plan.width, boxW + 2 * EDGE_GAP);
	plan.offX += (width - plan.width) * 0.5f;
	plan.width = width;
	const float left = width - EDGE_GAP - boxW;
	float top = EDGE_GAP;
	for (const Box& p : parts)
		if (p.right * plan.scale + plan.offX > left - CLEARANCE)
			top = std::max(top, p.bottom * plan.scale + plan.offY + CLEARANCE);
	plan.height = std::max(plan.height, top + boxH + EDGE_GAP);
	plan.block = Box(left, plan.height - EDGE_GAP - boxH, width - EDGE_GAP, plan.height - EDGE_GAP);
	return plan;
}

// The same, making the image wider instead.
static ExportPlan withBoxBeside(ExportPlan plan, const std::vector<Box>& parts, float boxW, float boxH) {
	const float height = std::max(plan.height, boxH + 2 * EDGE_GAP);
	plan.offY += (height - plan.height) * 0.5f;
	plan.height = height;
	const float top = height - EDGE_GAP - boxH;
	float left = EDGE_GAP;
	for (const Box& p : parts)
		if (p.bottom * plan.scale + plan.offY > top - CLEARANCE)
			left = std::max(left, p.right * plan.scale + plan.offX + CLEARANCE);
	plan.width = std::max(plan.width, left + boxW + EDGE_GAP);
	plan.block = Box(plan.width - EDGE_GAP - boxW, top, plan.width - EDGE_GAP, height - EDGE_GAP);
	return plan;
}

// Every corner is the bottom right one in a mirror. These turn the circuit over
// before a plan is made for it, and the plan back afterwards.
static std::vector<Box> mirrored(const std::vector<Box>& parts, float circuitW, float circuitH,
                                 bool leftSide, bool topSide) {
	std::vector<Box> out;
	for (const Box& p : parts)
		out.push_back(Box(leftSide ? circuitW - p.right : p.left, topSide ? circuitH - p.bottom : p.top,
		                  leftSide ? circuitW - p.left : p.right, topSide ? circuitH - p.top : p.bottom));
	return out;
}
static ExportPlan mirroredBack(ExportPlan plan, float circuitW, float circuitH, bool leftSide, bool topSide) {
	if (leftSide) {
		plan.offX = plan.width - plan.offX - circuitW * plan.scale;
		plan.block = Box(plan.width - plan.block.right, plan.block.top,
		                 plan.width - plan.block.left, plan.block.bottom);
	}
	if (topSide) {
		plan.offY = plan.height - plan.offY - circuitH * plan.scale;
		plan.block = Box(plan.block.left, plan.height - plan.block.bottom,
		                 plan.block.right, plan.height - plan.block.top);
	}
	return plan;
}

static bool fitsPage(const ExportPlan& plan) {
	return plan.width <= PAGE_WIDTH + 0.01f && plan.height <= PAGE_HEIGHT + 0.01f;
}

ExportPlan planExport(float circuitW, float circuitH, const std::vector<Box>& parts,
                      const TitleBlock& block, MeasureText measure) {
	float scale = std::min(std::min((PAGE_WIDTH - 2 * MARGIN) / circuitW,
	                                (PAGE_HEIGHT - 2 * MARGIN) / circuitH), MAX_CIRCUIT_SCALE);
	const std::vector<TitleField> fields = block.visibleFields();
	if (!block.enabled || fields.empty()) return trimmed(circuitW, circuitH, scale);

	const TitleBlockPlace place = block.place;
	const bool any = place == TitleBlockPlace::Auto;
	struct Corner { bool leftSide, topSide; std::vector<Box> parts; };
	std::vector<Corner> corners;   // in order of preference: across, then down
	auto addCorner = [&](TitleBlockPlace which, bool leftSide, bool topSide) {
		if (any || place == which)
			corners.push_back({ leftSide, topSide, mirrored(parts, circuitW, circuitH, leftSide, topSide) });
	};
	addCorner(TitleBlockPlace::TopLeft, true, true);
	addCorner(TitleBlockPlace::TopRight, false, true);
	addCorner(TitleBlockPlace::BottomLeft, true, false);
	addCorner(TitleBlockPlace::BottomRight, false, false);
	const std::vector<TitleBlockDrawing> shapes = cornerShapes(fields, measure);

	// Start as large as the page allows and shrink a little at a time until some way of
	// placing the block fits on the page too. Of several, the smallest image wins; if
	// they are as good as equal, the first.
	ExportPlan best;
	bool found = false;
	for (int tries = 0; tries < 300 && !found; tries++, scale *= 0.98f) {
		const ExportPlan bare = trimmed(circuitW, circuitH, scale);
		auto consider = [&](const ExportPlan& plan) {
			if (!fitsPage(plan)) return;
			if (found && plan.width * plan.height > 0.99f * best.width * best.height) return;
			best = plan;
			found = true;
		};
		for (const Corner& corner : corners) {
			for (const TitleBlockDrawing& shape : shapes) {
				ExportPlan below = withBoxBelow(bare, corner.parts, shape.width, shape.height);
				ExportPlan beside = withBoxBeside(bare, corner.parts, shape.width, shape.height);
				below.drawing = beside.drawing = shape;
				consider(mirroredBack(below, circuitW, circuitH, corner.leftSide, corner.topSide));
				consider(mirroredBack(beside, circuitW, circuitH, corner.leftSide, corner.topSide));
			}
		}
	}
	return best;
}

// A straight line from a to b, drawn as a thin filled box. A stroke's width is
// multiplied by the export's resolution and its "Bold" setting, which are meant for
// the circuit; a fill comes out exactly as wide as it is told to.
static void drawRule(Scene& scene, Point a, Point b, float width) {
	const float half = width * 0.5f;
	scene.fillRect(Point(std::min(a.x, b.x) - half, std::min(a.y, b.y) - half),
	               Point(std::max(a.x, b.x) + half, std::max(a.y, b.y) + half), Color(0, 0, 0));
}

void drawTitleBlock(Scene& scene, const ExportPlan& plan, const Transform& toDevice) {
	if (plan.block.empty()) return;

	// Points from the block's top left corner, with y pointing up: scene.text() expects
	// that, and would draw upside down otherwise. So every y below is negated.
	Transform page = toDevice;
	page.e += plan.block.left * toDevice.a;
	page.f += plan.block.top * toDevice.d;
	page.d = -toDevice.d;
	scene.setViewport(page);

	scene.fillRect(Point(0, -plan.drawing.height), Point(plan.drawing.width, 0), Color(1, 1, 1));
	const float width = std::max(1.0f / toDevice.a, RULE_WIDTH);   // never thinner than a pixel
	for (const TitleRule& rule : plan.drawing.rules)
		drawRule(scene, Point(rule.from.x, -rule.from.y), Point(rule.to.x, -rule.to.y), width);
	for (const TitleText& t : plan.drawing.texts)
		scene.text(Point(t.x, -t.y), t.text.c_str(), t.height,
		           t.faint ? Color(0.4f, 0.4f, 0.4f) : Color(0, 0, 0));
}

}  // namespace render
}  // namespace cl
