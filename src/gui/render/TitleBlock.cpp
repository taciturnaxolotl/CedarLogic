#include "render/TitleBlock.h"

#include <algorithm>

namespace cl {
namespace render {

// Sizes in points, 1/72 of an inch, on a Letter page the image fills: that is how
// these images are read, pasted into homework or printed. So the text is as easy to
// read whatever the circuit, the window, or the export resolution.
static const float LABEL_HEIGHT = 5.0f;
static const float VALUE_HEIGHT = 7.0f;
static const float LINE_GAP = 2.0f;
static const float CORNER_WIDTH = 205.0f;
static const float CORNER_PADDING = 3.0f;    // around the text in each box
static const float BANNER_PADDING = 4.5f;
static const float EDGE_GAP = 4.0f;          // between the corner box and the image's edge
static const float CLEARANCE = 5.0f;         // between the block and the circuit
static const float RULE_WIDTH = 0.75f;       // the lines around and between the fields

// The page inside one inch margins, in points.
static const float PAGE_WIDTH = 468.0f;
static const float PAGE_HEIGHT = 648.0f;

// The most of the image the block may take. Only an odd image, such as a very
// flat one, gets this far; there the text gives way before the circuit does.
static const float MAX_WIDTH_SHARE = 0.9f;
static const float MAX_HEIGHT_SHARE = 0.5f;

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

// How many of the image's pixels make a point, once it fills the page.
static float pixelsPerPoint(int deviceW, int deviceH) {
	return std::max(deviceW / PAGE_WIDTH, deviceH / PAGE_HEIGHT);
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
	float scale;     // pixels per point
	Layout() : width(0), height(0), padding(0), scale(0) {}
};

static Layout layOut(const TitleBlock& block, int deviceW, int deviceH, MeasureText measure) {
	Layout out;
	const std::vector<TitleField> fields = block.visibleFields();
	if (!block.enabled || fields.empty()) return out;

	const bool corner = block.layout == TitleBlockLayout::Corner;
	out.scale = pixelsPerPoint(deviceW, deviceH);
	out.padding = corner ? CORNER_PADDING : BANNER_PADDING;
	out.width = corner ? CORNER_WIDTH : deviceW / out.scale;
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

	// Scale it all down if it would take over the image.
	float scale = std::min(out.scale, MAX_HEIGHT_SHARE * deviceH / out.height);
	if (corner) scale = std::min(scale, MAX_WIDTH_SHARE * deviceW / out.width);
	if (!corner && scale < out.scale) {   // the banner still reaches across
		const float stretch = out.scale / scale;
		out.width *= stretch;
		for (Row& row : out.rows)
			for (Cell& cell : row.cells) { cell.left *= stretch; cell.width *= stretch; }
	}
	out.scale = scale;
	return out;
}

static Box boxFor(const TitleBlock& block, const Layout& layout, int deviceW, int deviceH) {
	if (layout.rows.empty()) return Box();
	const float h = layout.height * layout.scale;
	if (block.layout == TitleBlockLayout::Banner)
		return Box(0, deviceH - h, (float)deviceW, (float)deviceH);
	const float right = deviceW - EDGE_GAP * layout.scale;
	const float bottom = deviceH - EDGE_GAP * layout.scale;
	return Box(right - layout.width * layout.scale, bottom - h, right, bottom);
}

Box titleBlockBox(const TitleBlock& block, int deviceW, int deviceH, MeasureText measure) {
	return boxFor(block, layOut(block, deviceW, deviceH, measure), deviceW, deviceH);
}

// The circuit centered in the area areaW x areaH, with a little room around it.
static CircuitFit centered(float circuitW, float circuitH, float areaW, float areaH) {
	CircuitFit fit;
	fit.scale = 0.92f * std::min(areaW / circuitW, areaH / circuitH);
	fit.offX = (areaW - circuitW * fit.scale) * 0.5f;
	fit.offY = (areaH - circuitH * fit.scale) * 0.5f;
	return fit;
}

static bool isClear(const std::vector<Box>& parts, const Box& block, const CircuitFit& fit) {
	for (const Box& p : parts) {
		const Box drawn(p.left * fit.scale + fit.offX, p.top * fit.scale + fit.offY,
		                p.right * fit.scale + fit.offX, p.bottom * fit.scale + fit.offY);
		if (drawn.overlaps(block)) return false;
	}
	return true;
}

CircuitFit fitCircuit(float circuitW, float circuitH, const std::vector<Box>& parts,
                      const Box& block, int deviceW, int deviceH) {
	const float w = (float)deviceW, h = (float)deviceH;
	const CircuitFit whole = centered(circuitW, circuitH, w, h);
	if (block.empty()) return whole;

	// Two places that always work: entirely above the block, or entirely beside it.
	CircuitFit safe = centered(circuitW, circuitH, w, block.top);
	if (block.left <= 0) return safe;   // a banner leaves nothing beside it
	const CircuitFit beside = centered(circuitW, circuitH, block.left, h);
	if (beside.scale > safe.scale) safe = beside;

	// Often better: use the whole image, with the block in a corner the circuit
	// leaves empty. Start full size, try a few positions, and shrink a little at a
	// time until one is clear.
	const float gap = CLEARANCE * pixelsPerPoint(deviceW, deviceH);
	const Box keepOut(block.left - gap, block.top - gap, block.right + gap, block.bottom + gap);
	for (float scale = whole.scale; scale >= safe.scale; scale *= 0.98f) {
		const float middleX = (w - circuitW * scale) * 0.5f, leftX = 0.04f * w;
		const float middleY = (h - circuitH * scale) * 0.5f, topY = 0.04f * h;
		const CircuitFit tries[] = { { scale, middleX, middleY }, { scale, leftX, middleY },
		                             { scale, middleX, topY }, { scale, leftX, topY } };
		for (const CircuitFit& fit : tries)
			if (isClear(parts, keepOut, fit)) return fit;
	}
	return safe;
}

// A straight line from a to b, drawn as a thin filled box. A stroke's width is
// multiplied by the export's resolution and its "Bold" setting, which are meant for
// the circuit; a fill comes out exactly as wide as it is told to.
static void drawRule(Scene& scene, Point a, Point b, float width) {
	const float half = width * 0.5f;
	scene.fillRect(Point(std::min(a.x, b.x) - half, std::min(a.y, b.y) - half),
	               Point(std::max(a.x, b.x) + half, std::max(a.y, b.y) + half), Color(0, 0, 0));
}

void drawTitleBlock(Scene& scene, const TitleBlock& block, int deviceW, int deviceH,
                    MeasureText measure) {
	const Layout layout = layOut(block, deviceW, deviceH, measure);
	const Box box = boxFor(block, layout, deviceW, deviceH);
	if (box.empty()) return;

	// Device pixels with y pointing up from the bottom edge: scene.text() expects
	// y to point up, and would draw upside down otherwise.
	Transform page;
	page.d = -1;
	page.f = (float)deviceH;
	scene.setViewport(page);
	const float top = deviceH - box.top, bottom = deviceH - box.bottom;

	const bool ruled = block.layout == TitleBlockLayout::Corner;
	scene.fillRect(Point(box.left, bottom), Point(box.right, top), Color(1, 1, 1));

	const float scale = layout.scale;
	const float rule = std::max(1.0f, RULE_WIDTH * scale);   // never thinner than a pixel
	for (const Row& row : layout.rows) {
		const float rowTop = top - row.top * scale;
		if (row.top == 0 || ruled)
			drawRule(scene, Point(box.left, rowTop), Point(box.right, rowTop), rule);
		for (const Cell& cell : row.cells) {
			const float left = box.left + cell.left * scale;
			if (ruled && cell.left > 0)
				drawRule(scene, Point(left, rowTop), Point(left, rowTop - row.height * scale), rule);
			const float x = left + layout.padding * scale;
			float y = rowTop - layout.padding * scale;
			scene.text(Point(x, y), cell.label.c_str(), LABEL_HEIGHT * scale, Color(0.4f, 0.4f, 0.4f));
			y -= (LABEL_HEIGHT + LINE_GAP) * scale;
			for (const std::string& line : cell.lines) {
				scene.text(Point(x, y), line.c_str(), VALUE_HEIGHT * scale, Color(0, 0, 0));
				y -= (VALUE_HEIGHT + LINE_GAP) * scale;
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
