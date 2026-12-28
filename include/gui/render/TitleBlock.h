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

// Which corner of the image the block goes in.
enum class TitleBlockPlace {
	Auto,   // whichever leaves the circuit largest, then the image smallest
	TopLeft, TopRight, BottomLeft, BottomRight
};
struct TitleBlockPlaceInfo {
	TitleBlockPlace place;
	const char* key;    // names it in the config file
	const char* name;   // in the dialogs
};
const std::vector<TitleBlockPlaceInfo>& titleBlockPlaces();   // in the order of the enum

struct TitleBlock {
	bool enabled;
	TitleBlockPlace place;
	std::vector<TitleField> fields;   // drawn in this order
	TitleBlock() : enabled(false), place(TitleBlockPlace::Auto) {}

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

// The block's drawing, in points from its own top left corner with y pointing down.
struct TitleText {
	float x, y;         // of the top left of the text
	std::string text;
	float height;
	bool faint;         // a label rather than a value
};
struct TitleRule {
	Point from, to;
	TitleRule(Point from_, Point to_) : from(from_), to(to_) {}
};
struct TitleBlockDrawing {
	float width, height;
	bool complete;      // no text had to be cut short
	std::vector<TitleText> texts;
	std::vector<TitleRule> rules;
	TitleBlockDrawing() : width(0), height(0), complete(true) {}
};

// How an exported image is arranged. Everything is in points, 1/72 of an inch on
// a Letter page the image is pasted into, with y pointing down from the top left.
struct ExportPlan {
	float width, height;       // of the whole image
	float scale, offX, offY;   // a point p of the circuit lands on p * scale + offset
	Box block;                 // empty when there is nothing to draw
	TitleBlockDrawing drawing;
	ExportPlan() : width(0), height(0), scale(1), offX(0), offY(0) {}
};

// Arrange a circuit circuitW x circuitH in size, with `parts` (its gates and wires,
// measured from its top left corner), and a title block that touches none of them.
// The circuit is as large as a page allows, and the image is trimmed to what is in
// it. Depends on nothing else: not the window, and not the resolution.
ExportPlan planExport(float circuitW, float circuitH, const std::vector<Box>& parts,
                      const TitleBlock& block, MeasureText measure);

// Draw the block where `plan` put it. `toDevice` maps the plan's points to pixels.
// Changes the scene's viewport; the caller sets its own again afterwards.
void drawTitleBlock(Scene& scene, const ExportPlan& plan, const Transform& toDevice);

}  // namespace render
}  // namespace cl

#endif  // CL_RENDER_TITLEBLOCK_H
