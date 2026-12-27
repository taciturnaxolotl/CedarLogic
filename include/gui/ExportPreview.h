// The picture in the export window, and the bigger one it opens.

#pragma once

#include <functional>
#include <vector>
#include <wx/bitmap.h>
#include <wx/dialog.h>
#include <wx/image.h>
#include <wx/stattext.h>
#include <wx/window.h>

// A small picture of the export with a magnifying glass in its corner. Clicking
// anywhere on it calls `onClick`.
class ExportThumbnail : public wxWindow {
public:
	ExportThumbnail(wxWindow* parent, std::function<void()> onClick);
	void setBitmap(const wxBitmap& bitmap);
	// So that Enter still means "Export" when the window opens.
	bool AcceptsFocus() const override { return false; }

private:
	void onPaint(wxPaintEvent&);

	wxBitmap picture;
};

// An image to look at closely: the wheel zooms where the mouse is, dragging moves it.
class ImageView : public wxWindow {
public:
	ImageView(wxWindow* parent, const wxImage& image, std::function<void()> onZoom);

	double getZoom() const { return zoom; }   // screen pixels to one of the image's
	void zoomBy(double factor);               // around the middle of the window
	void setZoom(double newZoom);             // the same
	void fit();                               // all of it, and it stays so on resizing
	void moveBy(int dx, int dy);

private:
	wxSize screenSize() const;   // of this window, in the screen's own pixels
	double fitZoom() const;
	void zoomAt(double newZoom, double x, double y);   // keeping what is at x, y there
	void keepInView();
	void onPaint(wxPaintEvent&);
	void onWheel(wxMouseEvent& event);
	void onMouse(wxMouseEvent& event);

	std::vector<wxImage> sizes;   // the image, then half as big each time
	std::function<void()> zoomed;
	double zoom, left, top;       // left, top: the image's point at the window's corner
	bool fitted;
	wxPoint dragFrom;
};

// Shows the image exactly as it will be exported.
class ExportViewer : public wxDialog {
public:
	ExportViewer(wxWindow* parent, const wxImage& image);

private:
	ImageView* view;
	wxStaticText* zoomText;
};
