// TitleBlock -- the strip of details (date, file name, ...) under an exported
// circuit.
//
// The block is a list of fields. The drawing code never asks what a field is, so
// adding one, or hiding one, never means touching the drawing.

#ifndef CL_RENDER_TITLEBLOCK_H
#define CL_RENDER_TITLEBLOCK_H

#include <string>
#include <vector>

#include "Scene.h"

namespace cl {
namespace render {

// Names a field in code, so it can be found and hidden without comparing labels.
enum class TitleFieldId { Date, AppVersion, FileName, FileFormat, Page };

struct TitleField {
	TitleFieldId id;
	std::string label;   // UTF-8, small text above the value
	std::string value;   // UTF-8; a blank value is never drawn
	bool shown;          // false when the user has turned this field off
	TitleField(TitleFieldId id_, const std::string& label_, const std::string& value_)
		: id(id_), label(label_), value(value_), shown(true) {}
};

struct TitleBlock {
	bool enabled;
	std::vector<TitleField> fields;   // drawn in this order
	TitleBlock() : enabled(false) {}

	void add(TitleFieldId id, const std::string& label, const std::string& value) {
		fields.push_back(TitleField(id, label, value));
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

// Height of the strip in an image deviceH tall. 0 when there is nothing to draw,
// so the circuit gets the whole image back.
float titleBlockHeight(const TitleBlock& block, int deviceH);

// Draw the strip along the bottom of a deviceW x deviceH image. Changes the
// scene's viewport; the caller sets its own again afterwards.
void drawTitleBlock(Scene& scene, const TitleBlock& block, int deviceW, int deviceH,
                    MeasureText measure);

}  // namespace render
}  // namespace cl

#endif  // CL_RENDER_TITLEBLOCK_H
