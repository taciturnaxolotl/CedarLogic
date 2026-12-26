#include "render/TitleBlock.h"

#include <algorithm>

namespace cl {
namespace render {

// The strip's share of the image height. A share, not a pixel count, so it looks
// the same at every export resolution.
static const float STRIP_HEIGHT = 0.14f;

// One row of fields up to this many, two rows beyond it.
static const std::size_t MAX_FIELDS_IN_ONE_ROW = 6;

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

float titleBlockHeight(const TitleBlock& block, int deviceH) {
	if (!block.enabled || block.visibleFields().empty()) return 0.0f;
	return STRIP_HEIGHT * deviceH;
}

void drawTitleBlock(Scene& scene, const TitleBlock& block, int deviceW, int deviceH,
                    MeasureText measure) {
	const float stripH = titleBlockHeight(block, deviceH);
	if (stripH <= 0.0f) return;
	const float stripW = (float)deviceW;

	// Device pixels with y pointing up from the bottom edge: scene.text() expects
	// y to point up, and would draw upside down otherwise.
	Transform page;
	page.d = -1;
	page.f = (float)deviceH;
	scene.setViewport(page);

	scene.fillRect(Point(0, 0), Point(stripW, stripH), Color(1, 1, 1));
	const Point divider[] = { Point(0, stripH), Point(stripW, stripH) };
	scene.lines(divider, 2, Stroke(Color(0, 0, 0), 1.5f));

	// Text follows the height, except in a tall narrow image, where that would
	// leave no room across.
	const float unit = std::min((float)deviceH, 0.6f * deviceW);
	const float labelH = 0.017f * unit;
	const float gap = 0.009f * unit;
	const float valueH = 0.026f * unit;
	const float margin = 0.02f * unit;

	const std::vector<TitleField> fields = block.visibleFields();
	const std::size_t rows = fields.size() > MAX_FIELDS_IN_ONE_ROW ? 2 : 1;
	const std::size_t columns = (fields.size() + rows - 1) / rows;
	const float cellW = (stripW - 2 * margin) / columns;
	const float rowH = stripH / rows;
	const float padding = (rowH - labelH - gap - valueH) * 0.5f;

	for (std::size_t i = 0; i < fields.size(); i++) {
		const float x = margin + (i % columns) * cellW;
		const float top = stripH - (i / columns) * rowH - padding;
		const float maxW = cellW - margin;   // keeps neighbours apart
		const std::string label = fitText(fields[i].label, labelH, maxW, measure);
		const std::string value = fitText(fields[i].value, valueH, maxW, measure);
		scene.text(Point(x, top), label.c_str(), labelH, Color(0.4f, 0.4f, 0.4f));
		scene.text(Point(x, top - labelH - gap), value.c_str(), valueH, Color(0, 0, 0));
	}
}

}  // namespace render
}  // namespace cl
