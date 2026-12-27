#include "render/TitleBlock.h"

#include <algorithm>

namespace cl {
namespace render {

// Sizes in points, 1/72 of an inch, on a Letter page the image fills: that is how
// these images are read, pasted into a document or printed.
static const float LABEL_HEIGHT = 5.0f;
static const float VALUE_HEIGHT = 7.0f;
static const float LINE_GAP = 2.0f;
static const float CORNER_WIDTH = 205.0f;
static const float CORNER_PADDING = 3.0f;    // around the text in each box
static const float BANNER_PADDING = 4.5f;
static const float EDGE_GAP = 4.0f;          // between the corner box and the image's edge
static const float CLEARANCE = 5.0f;         // between the block and the circuit
static const float MARGIN = 6.0f;            // between the circuit and the image's edge
static const float RULE_WIDTH = 0.75f;       // the lines around and between the fields

// The page inside one inch margins, in points: the most an image may take.
static const float PAGE_WIDTH = 468.0f;
static const float PAGE_HEIGHT = 648.0f;

// The most points per grid square, so a lone gate does not fill a page.
static const float MAX_CIRCUIT_SCALE = 24.0f;

// Fields are laid out in columns; see columnsFor(). The corner box is this many
// across. The banner is wider, so it gets more of about the same size.
static const int CORNER_COLUMNS = 12;
static const int MAX_BANNER_COLUMNS = 24;

// Notes and custom fields may run to this many lines; the others get one.
static const std::size_t MAX_LINES = 3;

const std::vector<TitleFieldInfo>& titleFieldInfos() {
	static const std::vector<TitleFieldInfo> infos = {
		{ TitleFieldId::Author, "Author", "Author(s)", "Who made the circuit", true },
		{ TitleFieldId::Status, "Status", "Status", "Working, not working or not tested", false },
		{ TitleFieldId::Notes, "Notes", "Notes", "Anything worth knowing, up to three lines", false },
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

// How many columns a field asks for. Each is about 17 points wide.
static int columnsFor(TitleFieldId id) {
	switch (id) {
		case TitleFieldId::Notes:    return 12;
		case TitleFieldId::Author:   return 8;
		case TitleFieldId::FileName: return 8;
		case TitleFieldId::Custom:   return 6;
		default:                     return 4;
	}
}

// Where everything goes, in points from the block's top left corner.
struct Cell {
	std::string label;
	std::vector<std::string> lines;   // the value
	float left, width;
};
struct Row {
	std::vector<Cell> cells;
	float top, height;
};
struct Layout {
	std::vector<Row> rows;
	float width, height;
	float padding;   // around the text in each cell
	Layout() : width(0), height(0), padding(0) {}
};

// `bannerWidth` is how wide a banner has to be; the corner box has its own width.
static Layout layOut(const TitleBlock& block, float bannerWidth, MeasureText measure) {
	Layout out;
	const std::vector<TitleField> fields = block.visibleFields();
	if (!block.enabled || fields.empty()) return out;

	const bool corner = block.layout == TitleBlockLayout::Corner;
	out.padding = corner ? CORNER_PADDING : BANNER_PADDING;
	out.width = corner ? CORNER_WIDTH : bannerWidth;
	int columns = CORNER_COLUMNS;
	if (!corner) {
		const int fit = (int)(out.width * CORNER_COLUMNS / CORNER_WIDTH);
		columns = std::min(std::max(fit, CORNER_COLUMNS), MAX_BANNER_COLUMNS);
	}

	// Fill rows from the left, starting a new one when a field no longer fits.
	for (std::size_t i = 0; i < fields.size(); ) {
		std::size_t end = i;
		int used = 0;
		while (end < fields.size() && used + columnsFor(fields[end].id) <= columns)
			used += columnsFor(fields[end++].id);

		Row row;
		row.top = out.height;
		std::size_t mostLines = 1;
		float left = 0;
		for (; i < end; i++) {
			Cell cell;
			cell.left = left;
			// Columns nobody asked for are shared out, so no space is left empty.
			cell.width = out.width * columnsFor(fields[i].id) / used;
			const float textW = cell.width - 2 * out.padding;
			const bool wraps = fields[i].id == TitleFieldId::Notes || fields[i].id == TitleFieldId::Custom;
			const std::size_t maxLines = wraps ? MAX_LINES : 1;
			cell.label = fitText(fields[i].label, LABEL_HEIGHT, textW, measure);
			cell.lines = wrapText(fields[i].value, VALUE_HEIGHT, textW, maxLines, measure);
			mostLines = std::max(mostLines, cell.lines.size());
			left += cell.width;
			row.cells.push_back(cell);
		}
		row.height = 2 * out.padding + LABEL_HEIGHT + mostLines * (LINE_GAP + VALUE_HEIGHT);
		out.height += row.height;
		out.rows.push_back(row);
	}

	return out;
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

// Make room for a banner under the circuit.
static ExportPlan withBanner(ExportPlan plan, const TitleBlock& block, MeasureText measure) {
	const float width = std::max(plan.width, CORNER_WIDTH);
	plan.offX += (width - plan.width) * 0.5f;
	plan.width = width;
	const float top = plan.height;
	plan.height += layOut(block, width, measure).height;
	plan.block = Box(0, top, width, plan.height);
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

static bool fitsPage(const ExportPlan& plan) {
	return plan.width <= PAGE_WIDTH + 0.01f && plan.height <= PAGE_HEIGHT + 0.01f;
}

ExportPlan planExport(float circuitW, float circuitH, const std::vector<Box>& parts,
                      const TitleBlock& block, MeasureText measure) {
	float scale = std::min(std::min((PAGE_WIDTH - 2 * MARGIN) / circuitW,
	                                (PAGE_HEIGHT - 2 * MARGIN) / circuitH), MAX_CIRCUIT_SCALE);
	const Layout layout = layOut(block, PAGE_WIDTH, measure);
	if (layout.rows.empty()) return trimmed(circuitW, circuitH, scale);

	// Start as large as the page allows and shrink a little at a time until the block
	// fits on it too. A circuit wider than it is tall rarely has to shrink at all.
	ExportPlan best;
	for (int tries = 0; tries < 300; tries++, scale *= 0.98f) {
		const ExportPlan bare = trimmed(circuitW, circuitH, scale);
		if (block.layout == TitleBlockLayout::Banner) {
			best = withBanner(bare, block, measure);
			if (fitsPage(best)) break;
			continue;
		}
		const ExportPlan below = withBoxBelow(bare, parts, layout.width, layout.height);
		const ExportPlan beside = withBoxBeside(bare, parts, layout.width, layout.height);
		// Of two that fit, the one with less empty space.
		const bool belowWins = below.width * below.height <= beside.width * beside.height;
		best = fitsPage(below) && (belowWins || !fitsPage(beside)) ? below : beside;
		if (fitsPage(best)) break;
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

void drawTitleBlock(Scene& scene, const TitleBlock& block, const ExportPlan& plan,
                    const Transform& toDevice, MeasureText measure) {
	if (plan.block.empty()) return;
	const Box& box = plan.block;
	const Layout layout = layOut(block, box.right - box.left, measure);

	// Points, with y pointing up from the bottom edge: scene.text() expects y to
	// point up, and would draw upside down otherwise.
	Transform page = toDevice;
	page.d = -toDevice.d;
	page.f = toDevice.f + plan.height * toDevice.d;
	scene.setViewport(page);
	const float top = plan.height - box.top, bottom = plan.height - box.bottom;

	const bool ruled = block.layout == TitleBlockLayout::Corner;
	scene.fillRect(Point(box.left, bottom), Point(box.right, top), Color(1, 1, 1));

	const float rule = std::max(1.0f / toDevice.a, RULE_WIDTH);   // never thinner than a pixel
	for (const Row& row : layout.rows) {
		const float rowTop = top - row.top;
		if (row.top == 0 || ruled)
			drawRule(scene, Point(box.left, rowTop), Point(box.right, rowTop), rule);
		for (const Cell& cell : row.cells) {
			const float left = box.left + cell.left;
			if (ruled && cell.left > 0)
				drawRule(scene, Point(left, rowTop), Point(left, rowTop - row.height), rule);
			const float x = left + layout.padding;
			float y = rowTop - layout.padding;
			scene.text(Point(x, y), cell.label.c_str(), LABEL_HEIGHT, Color(0.4f, 0.4f, 0.4f));
			y -= LABEL_HEIGHT + LINE_GAP;
			for (const std::string& line : cell.lines) {
				scene.text(Point(x, y), line.c_str(), VALUE_HEIGHT, Color(0, 0, 0));
				y -= VALUE_HEIGHT + LINE_GAP;
			}
		}
	}
	if (ruled) {   // the top line is already there, from the first row
		drawRule(scene, Point(box.left, bottom), Point(box.right, bottom), rule);
		drawRule(scene, Point(box.left, bottom), Point(box.left, top), rule);
		drawRule(scene, Point(box.right, bottom), Point(box.right, top), rule);
	}
}

}  // namespace render
}  // namespace cl
