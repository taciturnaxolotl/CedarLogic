#include "ExportPreview.h"

#include <algorithm>
#include <cmath>
#include <wx/button.h>
#include <wx/dcbuffer.h>
#include <wx/display.h>
#include <wx/sizer.h>

#include "ToolbarIcons.h"

static const int GLASS = 24;           // across the magnifying glass
static const double ZOOM_STEP = 1.25;  // for each notch of the wheel
static const double MAX_ZOOM = 8;      // by then the pixels are big squares
static const double MAX_VECTOR_ZOOM = 40;

ExportThumbnail::ExportThumbnail(wxWindow* parent, std::function<void()> onClick)
	: wxWindow(parent, wxID_ANY) {
	SetCanFocus(false);
	SetBackgroundStyle(wxBG_STYLE_PAINT);
	SetBackgroundColour(*wxWHITE);   // what the magnifying glass has to stand out against
	SetCursor(wxCursor(wxCURSOR_MAGNIFIER));
	SetToolTip("Click to look closer");
	Bind(wxEVT_PAINT, &ExportThumbnail::onPaint, this);
	Bind(wxEVT_LEFT_UP, [onClick](wxMouseEvent&) { onClick(); });
}

void ExportThumbnail::setBitmap(const wxBitmap& bitmap) {
	picture = bitmap;
	Refresh();
}

void ExportThumbnail::onPaint(wxPaintEvent&) {
	wxAutoBufferedPaintDC dc(this);
	dc.SetBackground(wxBrush(GetParent()->GetBackgroundColour()));
	dc.Clear();
	if (!picture.IsOk()) return;
	dc.DrawBitmap(picture, 0, 0);

	const wxSize size = GetClientSize();
	const int corner = FromDIP(GLASS + 5);
	const wxBitmap glass = cl::toolbarIcon(this, "plus.magnifyingglass", 20, "zoomin",
	                                       wxSize(GLASS, GLASS)).GetBitmapFor(this);
	dc.DrawBitmap(glass, size.x - corner, size.y - corner, true);
}

ImageView::ImageView(wxWindow* parent, const ExportPicture& shown, std::function<void()> onZoom)
	: wxWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxWANTS_CHARS),
	  picture(shown), zoomed(onZoom), zoom(1), left(0), top(0), fitted(true) {
	// Shrinking an image a lot in one go skips thin lines. Starting from a copy that is
	// at most twice too big does not.
	if (!picture.paint) {
		sizes.push_back(picture.pixels);
		picture.width = picture.pixels.GetWidth();
		picture.height = picture.pixels.GetHeight();
	}
	while (!sizes.empty() && sizes.back().GetWidth() > 200 && sizes.back().GetHeight() > 200)
		sizes.push_back(sizes.back().Scale((sizes.back().GetWidth() + 1) / 2,
			(sizes.back().GetHeight() + 1) / 2, wxIMAGE_QUALITY_BOX_AVERAGE));

	SetBackgroundStyle(wxBG_STYLE_PAINT);
	SetCursor(wxCursor(wxCURSOR_HAND));
	Bind(wxEVT_PAINT, &ImageView::onPaint, this);
	Bind(wxEVT_MOUSEWHEEL, &ImageView::onWheel, this);
	for (const auto& type : { wxEVT_LEFT_DOWN, wxEVT_LEFT_UP, wxEVT_MIDDLE_DOWN, wxEVT_MIDDLE_UP,
	                          wxEVT_RIGHT_DOWN, wxEVT_RIGHT_UP, wxEVT_LEFT_DCLICK, wxEVT_MIDDLE_DCLICK,
	                          wxEVT_RIGHT_DCLICK, wxEVT_MOTION, wxEVT_ENTER_WINDOW })
		Bind(type, &ImageView::onMouse, this);
	Bind(wxEVT_MOUSE_CAPTURE_LOST, [](wxMouseCaptureLostEvent&) {});   // the drag just ends
	Bind(wxEVT_SIZE, [this](wxSizeEvent&) {
		if (fitted) fit();
		else keepInView();
	});
}

wxSize ImageView::screenSize() const {
	const double scale = GetContentScaleFactor();
	const wxSize size = GetClientSize();
	return wxSize(std::max(1, (int)std::lround(size.x * scale)),
	              std::max(1, (int)std::lround(size.y * scale)));
}

// All of the image, but pixels never bigger than they are.
double ImageView::fitZoom() const {
	const wxSize size = screenSize();
	const double fill = std::min((double)size.x / picture.width, (double)size.y / picture.height);
	return picture.paint ? fill : std::min(1.0, fill);
}

void ImageView::fit() {
	zoom = fitZoom();
	fitted = true;
	keepInView();
	zoomed();
}

void ImageView::zoomAt(double newZoom, double x, double y) {
	newZoom = std::max(fitZoom(), std::min(newZoom, picture.paint ? MAX_VECTOR_ZOOM : MAX_ZOOM));
	left += x / zoom - x / newZoom;
	top += y / zoom - y / newZoom;
	zoom = newZoom;
	fitted = zoom <= fitZoom();
	keepInView();
	zoomed();
}

void ImageView::setZoom(double newZoom) {
	const wxSize size = screenSize();
	zoomAt(newZoom, size.x * 0.5, size.y * 0.5);
}

void ImageView::zoomBy(double factor) { setZoom(zoom * factor); }

void ImageView::moveBy(int dx, int dy) {
	const double scale = GetContentScaleFactor();
	left -= dx * scale / zoom;
	top -= dy * scale / zoom;
	keepInView();
}

// In the middle if there is room to spare, and otherwise no empty space at the edges.
void ImageView::keepInView() {
	auto keep = [this](double& start, int window, int image) {
		const double room = image - window / zoom;
		start = room <= 0 ? room / 2 : std::max(0.0, std::min(start, room));
	};
	const wxSize size = screenSize();
	keep(left, size.x, picture.width);
	keep(top, size.y, picture.height);
	Refresh();
}

void ImageView::onPaint(wxPaintEvent&) {
	wxAutoBufferedPaintDC dc(this);
	const wxSize size = screenSize();
	wxImage shown(size.x, size.y);
	if (picture.paint) picture.paint(size.x, size.y, zoom, left, top, shown.GetData());
	else samplePixels(size, shown.GetData());
	wxBitmap bitmap(shown);
	bitmap.SetScaleFactor(GetContentScaleFactor());
	dc.DrawBitmap(bitmap, 0, 0);
}

void ImageView::samplePixels(const wxSize& size, unsigned char* out) const {
	std::size_t level = 0;
	while (level + 1 < sizes.size() && zoom * (2 << level) <= 1) level++;
	const wxImage& from = sizes[level];
	const int fromW = from.GetWidth(), fromH = from.GetHeight();
	const unsigned char* pixels = from.GetData();
	const double stepX = (double)fromW / sizes[0].GetWidth(), stepY = (double)fromH / sizes[0].GetHeight();
	const bool sharp = zoom >= 2;   // big enough to show the image's pixels as they are

	// Which two of the image's columns (or rows) to mix for each one on the screen.
	struct Mix { int a, b; float part; bool inside; };
	auto mixes = [&](int count, double start, double step, int limit) {
		std::vector<Mix> out(count);
		for (int i = 0; i < count; i++) {
			const double at = (start + (i + 0.5) / zoom) * step;
			const double lower = std::floor(sharp ? at : at - 0.5);
			auto within = [limit](double v) { return std::max(0, std::min((int)v, limit - 1)); };
			out[i] = { within(lower), within(sharp ? lower : lower + 1),
			           sharp ? 0.0f : (float)(at - 0.5 - lower), at >= 0 && at < limit };
		}
		return out;
	};
	const std::vector<Mix> columns = mixes(size.x, left, stepX, fromW);
	const std::vector<Mix> rows = mixes(size.y, top, stepY, fromH);

	for (const Mix& row : rows) {
		const unsigned char* above = pixels + 3L * row.a * fromW;
		const unsigned char* below = pixels + 3L * row.b * fromW;
		for (const Mix& column : columns) {
			for (int c = 0; c < 3; c++) {
				if (!row.inside || !column.inside) {
					*out++ = 128;   // gray around the image, so that its edges show
					continue;
				}
				const float t = above[3 * column.a + c] * (1 - column.part) + above[3 * column.b + c] * column.part;
				const float b = below[3 * column.a + c] * (1 - column.part) + below[3 * column.b + c] * column.part;
				*out++ = (unsigned char)(t * (1 - row.part) + b * row.part + 0.5f);
			}
		}
	}
}

void ImageView::onWheel(wxMouseEvent& event) {
	if (event.GetWheelAxis() != wxMOUSE_WHEEL_VERTICAL || event.GetWheelDelta() == 0) return;
	const double notches = (double)event.GetWheelRotation() / event.GetWheelDelta();
	const double scale = GetContentScaleFactor();
	zoomAt(zoom * std::pow(ZOOM_STEP, notches), event.GetX() * scale, event.GetY() * scale);
}

void ImageView::onMouse(wxMouseEvent& event) {
	if (event.Entering()) SetFocus();   // Windows sends the wheel to what has the focus
	if (event.ButtonDown() || event.ButtonDClick()) {   // any of the three buttons
		dragFrom = event.GetPosition();
		if (!HasCapture()) CaptureMouse();
	} else if (event.ButtonUp()) {
		if (HasCapture() && !event.LeftIsDown() && !event.MiddleIsDown() && !event.RightIsDown())
			ReleaseMouse();
	} else if (event.Dragging() && HasCapture()) {
		const wxPoint moved = event.GetPosition() - dragFrom;
		dragFrom = event.GetPosition();
		moveBy(moved.x, moved.y);
	}
}

ExportViewer::ExportViewer(wxWindow* parent, const ExportPicture& picture, const wxString& format)
	: wxDialog(parent, wxID_ANY, "Export Preview - " + format, wxDefaultPosition, wxDefaultSize,
	           wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxMAXIMIZE_BOX), view(nullptr) {
	zoomText = new wxStaticText(this, wxID_ANY, "");
	view = new ImageView(this, picture, [this]() {
		if (view) zoomText->SetLabel(wxString::Format("%d%%", (int)std::lround(view->getZoom() * 100)));
	});

	wxBoxSizer* bar = new wxBoxSizer(wxHORIZONTAL);
	auto addButton = [&](const wxString& label, std::function<void()> action) {
		wxButton* button = new wxButton(this, wxID_ANY, label);
		button->Bind(wxEVT_BUTTON, [action](wxCommandEvent&) { action(); });
		bar->Add(button, 0, wxRIGHT, 8);
	};
	addButton("Zoom Out", [this]() { view->zoomBy(1 / ZOOM_STEP); });
	addButton("Zoom In", [this]() { view->zoomBy(ZOOM_STEP); });
	addButton("Fit", [this]() { view->fit(); });
	addButton("Actual Size", [this]() { view->setZoom(1); });
	bar->Add(zoomText, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
	bar->AddStretchSpacer();
	bar->Add(new wxButton(this, wxID_CANCEL, "Close"));   // wxID_CANCEL: Esc closes it too

	wxBoxSizer* all = new wxBoxSizer(wxVERTICAL);
	all->Add(view, 1, wxEXPAND);
	all->Add(bar, 0, wxEXPAND | wxALL, 10);
	SetSizer(all);
	SetMinSize(ClientToWindowSize(wxSize(all->CalcMin().x, FromDIP(300))));
	const wxSize screen = wxDisplay(parent).GetClientArea().GetSize();
	SetSize(screen.x * 9 / 10, screen.y * 9 / 10);
	Centre();
	view->SetFocus();

	Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& event) {
		const int step = FromDIP(60);
		switch (event.GetUnicodeKey() ? (int)event.GetUnicodeKey() : event.GetKeyCode()) {
			case '+': case '=': case WXK_NUMPAD_ADD:      view->zoomBy(ZOOM_STEP); break;
			case '-': case WXK_NUMPAD_SUBTRACT:           view->zoomBy(1 / ZOOM_STEP); break;
			case '0': case WXK_NUMPAD0:                   view->fit(); break;
			case WXK_LEFT:                                view->moveBy(step, 0); break;
			case WXK_RIGHT:                               view->moveBy(-step, 0); break;
			case WXK_UP:                                  view->moveBy(0, step); break;
			case WXK_DOWN:                                view->moveBy(0, -step); break;
			default:                                      event.Skip();
		}
	});
}
