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
static const float MAX_HEIGHT_SHARE = 0.45f;

// The banner puts up to this many fields in one row, and uses two beyond it.
static const std::size_t MAX_FIELDS_IN_ONE_ROW = 6;

// The corner box is this many columns across; see columnsFor().
static const int CORNER_COLUMNS = 6;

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

// How many of the image's pixels make a point, once it fills the page.
static float pixelsPerPoint(int deviceW, int deviceH) {
	return std::max(deviceW / PAGE_WIDTH, deviceH / PAGE_HEIGHT);
}

// How much of the corner box's width a field asks for.
static int columnsFor(TitleFieldId id) {
	switch (id) {
		case TitleFieldId::FileName: return 4;
		default:                     return 2;
	}
}

// Fill rows from the left, starting a new one when a field no longer fits.
static std::vector<std::vector<TitleField>> cornerRows(const std::vector<TitleField>& fields) {
	std::vector<std::vector<TitleField>> rows;
	int used = CORNER_COLUMNS;
	for (const TitleField& field : fields) {
		const int columns = columnsFor(field.id);
		if (used + columns > CORNER_COLUMNS) {
			rows.push_back(std::vector<TitleField>());
			used = 0;
		}
		rows.back().push_back(field);
		used += columns;
	}
	return rows;
}

static std::vector<std::vector<TitleField>> bannerRows(const std::vector<TitleField>& fields) {
	const std::size_t rows = fields.size() > MAX_FIELDS_IN_ONE_ROW ? 2 : 1;
	const std::size_t perRow = (fields.size() + rows - 1) / rows;
	std::vector<std::vector<TitleField>> result;
	for (std::size_t i = 0; i < fields.size(); i++) {
		if (i % perRow == 0) result.push_back(std::vector<TitleField>());
		result.back().push_back(fields[i]);
	}
	return result;
}

static std::vector<std::vector<TitleField>> layoutRows(const TitleBlock& block) {
	return block.layout == TitleBlockLayout::Corner ? cornerRows(block.visibleFields())
	                                                : bannerRows(block.visibleFields());
}

static float rowPadding(const TitleBlock& block) {
	return block.layout == TitleBlockLayout::Corner ? CORNER_PADDING : BANNER_PADDING;
}

static float rowHeight(const TitleBlock& block) {
	return LABEL_HEIGHT + LINE_GAP + VALUE_HEIGHT + 2 * rowPadding(block);
}

// pixelsPerPoint(), reduced if the block would otherwise take over the image.
static float blockScale(const TitleBlock& block, int deviceW, int deviceH) {
	const float blockH = rowHeight(block) * layoutRows(block).size();
	float scale = std::min(pixelsPerPoint(deviceW, deviceH), MAX_HEIGHT_SHARE * deviceH / blockH);
	if (block.layout == TitleBlockLayout::Corner)
		scale = std::min(scale, MAX_WIDTH_SHARE * deviceW / CORNER_WIDTH);
	return scale;
}

Box titleBlockBox(const TitleBlock& block, int deviceW, int deviceH) {
	if (!block.enabled || block.visibleFields().empty()) return Box();
	const float scale = blockScale(block, deviceW, deviceH);
	const float h = rowHeight(block) * layoutRows(block).size() * scale;
	if (block.layout == TitleBlockLayout::Banner)
		return Box(0, deviceH - h, (float)deviceW, (float)deviceH);
	const float right = deviceW - EDGE_GAP * scale;
	const float bottom = deviceH - EDGE_GAP * scale;
	return Box(right - CORNER_WIDTH * scale, bottom - h, right, bottom);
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
	const Box box = titleBlockBox(block, deviceW, deviceH);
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

	const float scale = blockScale(block, deviceW, deviceH);
	const float rule = std::max(1.0f, RULE_WIDTH * scale);   // never thinner than a pixel
	const float labelH = LABEL_HEIGHT * scale;
	const float valueH = VALUE_HEIGHT * scale;
	const float padding = rowPadding(block) * scale;
	const std::vector<std::vector<TitleField>> rows = layoutRows(block);
	const float rowH = (top - bottom) / rows.size();

	for (std::size_t r = 0; r < rows.size(); r++) {
		const float rowTop = top - r * rowH;
		if (r == 0 || ruled)
			drawRule(scene, Point(box.left, rowTop), Point(box.right, rowTop), rule);

		// A row's fields share its full width, so no space is left empty.
		int total = 0;
		for (const TitleField& field : rows[r]) total += ruled ? columnsFor(field.id) : 1;
		float left = box.left;
		for (std::size_t i = 0; i < rows[r].size(); i++) {
			const TitleField& field = rows[r][i];
			const float width = (box.right - box.left) * (ruled ? columnsFor(field.id) : 1) / total;
			if (ruled && i > 0)
				drawRule(scene, Point(left, rowTop), Point(left, rowTop - rowH), rule);
			const float maxW = width - 2 * padding;
			const std::string label = fitText(field.label, labelH, maxW, measure);
			const std::string value = fitText(field.value, valueH, maxW, measure);
			const float textTop = rowTop - padding;
			scene.text(Point(left + padding, textTop), label.c_str(), labelH,
			           Color(0.4f, 0.4f, 0.4f));
			scene.text(Point(left + padding, textTop - labelH - LINE_GAP * scale), value.c_str(),
			           valueH, Color(0, 0, 0));
			left += width;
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
