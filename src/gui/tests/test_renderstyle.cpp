#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "render/RenderStyle.h"

using cl::render::RenderStyle;

TEST_CASE("an export never shows the selection") {
	for (bool grid : {false, true})
		for (bool noColor : {false, true})
			CHECK_FALSE(RenderStyle::forExport(grid, noColor).showSelection);
}

TEST_CASE("an export shows the grid only when asked") {
	for (bool noColor : {false, true}) {
		CHECK(RenderStyle::forExport(true, noColor).showGrid);
		CHECK_FALSE(RenderStyle::forExport(false, noColor).showGrid);
	}
}

TEST_CASE("a black and white export drops color and live state") {
	const RenderStyle color = RenderStyle::forExport(false, false);
	CHECK(color.colorOutput);
	CHECK(color.showLiveState);

	const RenderStyle mono = RenderStyle::forExport(false, true);
	CHECK_FALSE(mono.colorOutput);
	CHECK_FALSE(mono.showLiveState);
}
