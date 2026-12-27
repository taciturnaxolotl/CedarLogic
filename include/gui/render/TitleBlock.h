// TitleBlock -- the details (date, file name, ...) drawn beside an exported circuit.
//
// The block is a list of fields. The drawing code only knows how wide a field
// wants to be, so adding one, or hiding one, never means touching the drawing.

#ifndef CL_RENDER_TITLEBLOCK_H
#define CL_RENDER_TITLEBLOCK_H

#include <string>
#include <vector>

#include "Scene.h"

namespace cl {
namespace render {

// Names a field in code, so it can be found and hidden without comparing labels.
enum class TitleFieldId {
	Author, Status, Notes, FileName, Page, Date, AppVersion, FileFormat,
	Custom   // any the user made up; it has no TitleFieldInfo
};

// Everything the app says about a built-in field, in the order the block shows them.
struct TitleFieldInfo {
	TitleFieldId id;
	const char* key;       // names it in the config file; changing one forgets the user's choice
	const char* name;
	const char* meaning;   // explains it in the settings
	bool shownByDefault;
};
const std::vector<TitleFieldInfo>& titleFieldInfos();
const TitleFieldInfo& titleFieldInfo(TitleFieldId id);

struct TitleField {
	TitleFieldId id;
	std::string label;   // UTF-8, small text above the value
	std::string value;   // UTF-8; a blank value is never drawn
	bool shown;          // false when the user has turned this field off
	TitleField(TitleFieldId id_, const std::string& label_, const std::string& value_)
		: id(id_), label(label_), value(value_), shown(true) {}
};

// How the block looks. Both show the same fields by the same rules.
enum class TitleBlockLayout {
	Corner,   // a compact ruled box in the bottom right corner
	Banner    // a plain strip along the bottom
};

struct TitleBlock {
	bool enabled;
	TitleBlockLayout layout;
	std::vector<TitleField> fields;   // drawn in this order
	TitleBlock() : enabled(false), layout(TitleBlockLayout::Corner) {}

	void add(TitleFieldId id, const std::string& value) {
		fields.push_back(TitleField(id, titleFieldInfo(id).name, value));
	}
	void addCustom(const std::string& label, const std::string& value) {
		fields.push_back(TitleField(TitleFieldId::Custom, label, value));
	}
	void setShown(TitleFieldId id, bool shown);

	// The fields to draw: turned on, and with something to say.
	std::vector<TitleField> visibleFields() const;
};

// Measures UTF-8 text at a given height; measuredTextWidth in the app, a
// stand-in in the tests.
typedef float (*MeasureText)(const char* utf8, float pixelHeight);

// `text`, cut short with "..." if it is wider than maxWidth.
std::string fitText(const std::string& text, float pixelHeight, float maxWidth,
                    MeasureText measure);

// `text` split between words into at most maxLines lines no wider than maxWidth.
// What does not fit is cut short with "..." at the end of the last one.
std::vector<std::string> wrapText(const std::string& text, float pixelHeight, float maxWidth,
                                  std::size_t maxLines, MeasureText measure);

// A rectangle with y pointing down, as in an image.
struct Box {
	float left, top, right, bottom;
	Box() : left(0), top(0), right(0), bottom(0) {}
	Box(float l, float t, float r, float b) : left(l), top(t), right(r), bottom(b) {}
	bool empty() const { return right <= left || bottom <= top; }
	bool overlaps(const Box& o) const {
		return left < o.right && o.left < right && top < o.bottom && o.top < bottom;
	}
};

// Where the block goes in a deviceW x deviceH image. Empty when there is nothing
// to draw.
Box titleBlockBox(const TitleBlock& block, int deviceW, int deviceH, MeasureText measure);

// Where to draw the circuit: a point p in it lands on p * scale + offset.
struct CircuitFit {
	float scale, offX, offY;
};

// Fit a circuit circuitW x circuitH in size into the image, as large as it goes
// without any of `parts` (its gates and wires, measured from the circuit's top
// left corner) touching `block`.
CircuitFit fitCircuit(float circuitW, float circuitH, const std::vector<Box>& parts,
                      const Box& block, int deviceW, int deviceH);

// Draw the block at titleBlockBox(). Changes the scene's viewport; the caller sets
// its own again afterwards.
void drawTitleBlock(Scene& scene, const TitleBlock& block, int deviceW, int deviceH,
                    MeasureText measure);

}  // namespace render
}  // namespace cl

#endif  // CL_RENDER_TITLEBLOCK_H
