// SkiaBackend -- Ganesh GL context + surfaces + G0 probe. See SkiaBackend.h.

#ifdef WITH_SKIA

#include "render/SkiaBackend.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "core/SkCanvas.h"
#include "core/SkRect.h"
#include "svg/SkSVGCanvas.h"
#include "core/SkColor.h"
#include "core/SkColorSpace.h"
#include "core/SkDocument.h"
#include "core/SkFont.h"
#include "core/SkFontTypes.h"
#include <cstring>
#include "core/SkImage.h"
#include "core/SkPicture.h"
#include "core/SkPictureRecorder.h"
#include "core/SkPixmap.h"
#include "core/SkRect.h"
#include "core/SkSamplingOptions.h"
#include "core/SkStream.h"
#include "encode/SkPngEncoder.h"
#include "render/SkiaProbe.h"
#include "render/RendererHealth.h"
#include "render/RasterPresent.h"
#include "render/SkiaScene.h"
#include "core/SkFontMetrics.h"
#include "core/SkFontMgr.h"
#include "core/SkFontStyle.h"
#include "core/SkImageInfo.h"
#include "core/SkMatrix.h"
#include "core/SkPaint.h"
#include "core/SkPath.h"
#include "core/SkSurface.h"
#include "core/SkSurfaceProps.h"
#include "core/SkTypeface.h"
#include "docs/SkPDFDocument.h"
#include "gpu/GrBackendSurface.h"
#include "gpu/GrDirectContext.h"
#include "gpu/GrTypes.h"
#include "gpu/gl/GrGLAssembleInterface.h"
#include "gpu/gl/GrGLInterface.h"
#include "gpu/gl/GrGLTypes.h"
#include "gpu/ganesh/SkSurfaceGanesh.h"
#include "gpu/ganesh/gl/GrGLBackendSurface.h"
#include "gpu/ganesh/gl/GrGLDirectContext.h"
#include "ports/SkFontMgr_directory.h"
#include "ports/SkFontMgr_empty.h"
#ifdef CEDAR_SKIA_FONTCONFIG
#include "ports/SkFontMgr_fontconfig.h"
#ifdef CEDAR_SKIA_FONTCONFIG_SCANNER
#include "ports/SkFontScanner_FreeType.h"
#endif
#endif
#ifdef __linux__
#include <dlfcn.h>
#endif


namespace cl {
namespace render {
namespace {
// Sized GL internal format for an 8-bit RGBA framebuffer (GL_RGBA8). Declared
// locally to avoid pulling a platform GL header into this TU.
const unsigned int kGLRGBA8 = 0x8058;

#ifdef __linux__
// Skia's "native" GL interface on Linux is GLX and nothing else: MakeGLX hands
// back null the moment glXGetCurrentContext() does. On a Wayland session
// wxGLCanvas makes an EGL context, so there is no GLX context to find, Ganesh
// was given nothing, and every Wayland user fell back to drawing on the
// processor behind the "Rendering issue" dialog.
//
// Assemble the interface from EGL instead. libEGL is already in the process --
// wx loaded it to create the context -- so it is reached through the dynamic
// linker rather than added to the link line, which keeps the app running on
// machines that have no EGL at all.
typedef GrGLFuncPtr (*EGLGetProcAddressFn)(const char*);
typedef void* (*EGLGetCurrentContextFn)();

GrGLFuncPtr eglGetGLProc(void* ctx, const char name[]) {
	EGLGetProcAddressFn getProc = reinterpret_cast<EGLGetProcAddressFn>(ctx);
	if (GrGLFuncPtr p = getProc(name)) return p;
	// EGL before 1.5 only promises extension entry points, so core ones come
	// from the GL dispatch library the app already links.
	return reinterpret_cast<GrGLFuncPtr>(dlsym(RTLD_DEFAULT, name));
}

sk_sp<const GrGLInterface> makeEGLInterface() {
	void* getProc = dlsym(RTLD_DEFAULT, "eglGetProcAddress");
	if (!getProc) return nullptr;
	// No current EGL context means EGL is loaded but unused (an X11 session
	// where GLX is the real path), and an interface assembled here would
	// describe nothing.
	EGLGetCurrentContextFn current = reinterpret_cast<EGLGetCurrentContextFn>(
		dlsym(RTLD_DEFAULT, "eglGetCurrentContext"));
	if (!current || !current()) return nullptr;
	return GrGLMakeAssembledInterface(getProc, eglGetGLProc);
}
#endif

// Where a bundled face may be found, set once at startup (see setFontSearchDir).
// Empty until then, and empty in headless tools that never call it.
std::string gFontSearchDir;

// The default face, resolved once for the whole process. A typeface is CPU-side
// and knows nothing about GL, so every backend shares one rather than each
// canvas re-walking the font search order and paying for it again.
sk_sp<SkFontMgr> gFontMgr;
sk_sp<SkTypeface> gTypeface;
SkFont* gFont = nullptr;
bool gFontTried = false;
}  // namespace

void setFontSearchDir(const char* dir) {
	gFontSearchDir = (dir && *dir) ? dir : "";
}

SkiaBackend::SkiaBackend(size_t cacheBudgetBytes)
		: fCacheBudget(cacheBudgetBytes) {}

SkiaBackend::~SkiaBackend() {
	// Order matters, and the declaration order already arranges it: the caches
	// hold GPU-backed objects, so they must let go before the context they were
	// made on. Done by hand here as well, because the rule is easy to break by
	// reordering fields and the symptom would be a crash on closing a tab.
	fMinimapCache.reset();
	fScenePicture.reset();
}

void SkiaBackend::abandon() {
	fMinimapCache.reset();
	fScenePicture.reset();
	if (fContext) fContext->abandonContext();
	fContext.reset();
	fInterface.reset();
}

bool SkiaBackend::ensureContext() {
	if (fContext) return true;
	// The test hook, so the blank-canvas path can be walked on a machine whose
	// graphics are fine. See RendererHealth.h.
	if (forceGLFailure()) return false;
	fInterface = GrGLMakeNativeInterface();
#ifdef __linux__
	// GLX found nothing; this is a Wayland session. See makeEGLInterface.
	if (!fInterface) fInterface = makeEGLInterface();
#endif
	fContext = GrDirectContexts::MakeGL(fInterface);
	// Cap the cache. Skia's default suits a process with one context; there is now
	// one per canvas, and how many canvases exist is the user's choice.
	if (fContext) fContext->setResourceCacheLimit(fCacheBudget);
	return fContext != nullptr;
}

// Say once why the window cannot be painted. Every failure here ends as an
// unpainted window, which on its own points nowhere -- and the two causes want
// opposite fixes: a GL context Ganesh will not accept is a driver problem, a
// framebuffer it will not wrap is ours. RendererHealth keeps the answer so the
// app can tell the user rather than leaving a blank rectangle to do it.
static void reportWindowSurfaceFailure(const char* what) {
	noteRendererFailure(what);
}

sk_sp<SkSurface> SkiaBackend::windowSurface(int width, int height, int fboId,
                                            int sampleCount, int stencilBits) {
	if (!ensureContext()) {
		reportWindowSurfaceFailure("no GL context for Ganesh");
		return nullptr;
	}

	GrGLFramebufferInfo info;
	info.fFBOID = static_cast<GrGLuint>(fboId);
	info.fFormat = kGLRGBA8;

	GrBackendRenderTarget target = GrBackendRenderTargets::MakeGL(
		width, height, sampleCount, stencilBits, info);

	SkSurfaceProps props;
	sk_sp<SkSurface> surface = SkSurfaces::WrapBackendRenderTarget(
		fContext.get(), target, kBottomLeft_GrSurfaceOrigin,
		kRGBA_8888_SkColorType, nullptr, &props);
	if (!surface) reportWindowSurfaceFailure("the window framebuffer would not wrap");
	return surface;
}

sk_sp<SkSurface> SkiaBackend::rasterSurface(int width, int height) {
	return SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height));
}

const SkFont* SkiaBackend::defaultFont() {
	if (gFontTried) return gFont;
	gFontTried = true;

	// Resolve a face at runtime, most-specific first, so text works with no
	// configuration:
	//   1. CEDAR_FONT_FILE     -- explicit override (a single .ttf)
	//   2. <resources>/res/LabelFont.ttf -- a face bundled with the app, if we
	//                             ship one (setFontSearchDir supplies the root)
	//   3. a platform system sans-serif at its well-known path
	//   4. fontconfig, where the build has it -- the only reliable answer on
	//      Linux, whose font layout differs per distro and is absent on NixOS
	//   5. CEDAR_FONT_DIR      -- a directory of faces, the last resort
	// The platform list ends on the first hit; on Windows that is real Arial,
	// which matches the GL renderer's baked arial.glf atlas.
	//
	// An EMPTY custom manager, not a directory one: makeFromFile takes a full
	// path and needs no preloaded families, while SkFontMgr_New_Custom_Directory
	// eagerly walks its directory tree (every file, every depth) in the
	// constructor. Handing it "." froze the first paint for as long as the
	// working directory was large.
	gFontMgr = SkFontMgr_New_Custom_Empty();
	if (!gFontMgr) return gFont;

	// Bold faces first: the GL renderer's baked arial.glf atlas is bold, so
	// schematic labels read heavier than a book weight. Matching it keeps Skia
	// output visually identical to the legacy renderer. Regular is the fallback.
	const char* env = std::getenv("CEDAR_FONT_FILE");
	// The bundled face lives under the app's resources dir, which is nowhere near
	// the working directory once the app is launched from a menu entry.
	const std::string bundled = gFontSearchDir.empty()
		? std::string() : gFontSearchDir + "res/LabelFont.ttf";
	const char* candidates[] = {
		env,
		bundled.empty() ? nullptr : bundled.c_str(),
#if defined(_WIN32)
		"C:/Windows/Fonts/arialbd.ttf",
		"C:/Windows/Fonts/arial.ttf",
		"C:/Windows/Fonts/segoeui.ttf",
#elif defined(__APPLE__)
		"/Library/Fonts/Arial Bold.ttf",
		"/System/Library/Fonts/Helvetica.ttc",
		"/Library/Fonts/Arial.ttf",
#else
		"/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
		"/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
		"/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
		"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
		"/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf",
		"/usr/share/fonts/dejavu/DejaVuSans.ttf",
#endif
	};
	for (const char* path : candidates) {
		if (!path || !*path) continue;
		gTypeface = gFontMgr->makeFromFile(path, 0);
		if (gTypeface) break;
	}

#ifdef CEDAR_SKIA_FONTCONFIG
	// Ask fontconfig for the system sans-serif. Hardcoded paths only ever covered
	// Debian and Ubuntu; fontconfig is how every Linux answers this question, and
	// it is the only answer on distros that have no /usr/share/fonts at all.
	if (!gTypeface) {
#ifdef CEDAR_SKIA_FONTCONFIG_SCANNER
		sk_sp<SkFontMgr> fc = SkFontMgr_New_FontConfig(
			nullptr, SkFontScanner_Make_FreeType());   // post-m124 signature
#else
		sk_sp<SkFontMgr> fc = SkFontMgr_New_FontConfig(nullptr);
#endif
		if (fc) {
			// legacyMakeTypeface first: with a null family this is the request
			// fontconfig actually resolves ("whatever the system defaults to"),
			// where matchFamilyStyle wants a real family name.
			gTypeface = fc->legacyMakeTypeface(nullptr, SkFontStyle::Bold());
			if (!gTypeface) {
				gTypeface = fc->matchFamilyStyle("sans-serif", SkFontStyle::Bold());
			}
			if (gTypeface) gFontMgr = fc;
		}
	}
#endif

	// Last resort: a directory of faces via CEDAR_FONT_DIR.
	if (!gTypeface) {
		const char* dir = std::getenv("CEDAR_FONT_DIR");
		if (dir && *dir) {
			sk_sp<SkFontMgr> dm = SkFontMgr_New_Custom_Directory(dir);
			if (dm) {
				gTypeface = dm->matchFamilyStyle(nullptr, SkFontStyle::Normal());
				if (!gTypeface) {
					gTypeface = dm->legacyMakeTypeface(nullptr,
					                                   SkFontStyle::Normal());
				}
			}
		}
	}

	if (gTypeface) gFont = new SkFont(gTypeface, 12.0f);
	return gFont;
}

void SkiaBackend::probe(SkSurface* surface) {
	if (!surface) return;
	SkCanvas* canvas = surface->getCanvas();
	canvas->clear(SK_ColorWHITE);

	SkPaint stroke;
	stroke.setAntiAlias(true);
	stroke.setStyle(SkPaint::kStroke_Style);
	stroke.setStrokeWidth(3.0f);
	stroke.setColor(SK_ColorBLACK);

	SkPath path;
	path.moveTo(20, 20);
	path.lineTo(120, 60);
	path.quadTo(160, 20, 200, 80);
	canvas->drawPath(path, stroke);

	const SkFont* font = defaultFont();
	if (font) {
		SkPaint text;
		text.setAntiAlias(true);
		text.setColor(SK_ColorBLACK);
		canvas->drawString("CedarLogic + Skia", 20, 140, *font, text);
	}

	if (fContext) fContext->flushAndSubmit();
}

bool skiaProbeToPng(const char* path, int width, int height) {
	// A backend of its own, and never a GL one: the probe draws into a raster
	// surface, so it runs with no window and no GL context at all. That is the
	// whole point of it -- evidence that Skia rasterizes on this machine, taken
	// without needing a machine that can open a window.
	SkiaBackend backend;
	sk_sp<SkSurface> surface = SkiaBackend::rasterSurface(width, height);
	if (!surface) return false;
	backend.probe(surface.get());  // draws the path + text (no GPU flush needed)

	sk_sp<SkImage> image = surface->makeImageSnapshot();
	if (!image) return false;
	SkPixmap pixmap;
	if (!image->peekPixels(&pixmap)) return false;

	SkFILEWStream out(path);
	if (!out.isValid()) return false;
	return SkPngEncoder::Encode(&out, pixmap, SkPngEncoder::Options{});
}

// Copy a surface out as tightly packed RGB.
static bool readRGB(SkSurface* surface, int width, int height, unsigned char* outRgb) {
	// Read back straight into a tightly packed RGB buffer: wxImage owns its data
	// as 3-byte RGB, so let Skia do the N32 -> RGB conversion during readPixels
	// rather than unpacking by hand.
	SkImageInfo info = SkImageInfo::Make(width, height, kRGB_888x_SkColorType,
	                                     kUnpremul_SkAlphaType);
	std::vector<unsigned char> tmp((size_t)width * height * 4);
	if (!surface->readPixels(info, tmp.data(), (size_t)width * 4, 0, 0)) return false;
	for (size_t i = 0, n = (size_t)width * height; i < n; i++) {
		outRgb[i * 3 + 0] = tmp[i * 4 + 0];
		outRgb[i * 3 + 1] = tmp[i * 4 + 1];
		outRgb[i * 3 + 2] = tmp[i * 4 + 2];
	}
	return true;
}

bool skiaRenderToRGB(int width, int height,
                     const std::function<void(Scene&)>& draw,
                     unsigned char* outRgb, float strokeScale) {
	if (width <= 0 || height <= 0 || !outRgb) return false;
	sk_sp<SkSurface> surface = SkiaBackend::rasterSurface(width, height);
	if (!surface) return false;
	surface->getCanvas()->clear(SK_ColorWHITE);

	SkiaScene scene(surface->getCanvas(), SkiaBackend::defaultFont(), strokeScale);
	draw(scene);

	return readRGB(surface.get(), width, height, outRgb);
}

VectorPicture skiaRecord(int width, int height, const std::function<void(Scene&)>& draw,
                         float strokeScale) {
	const SkRect bounds = SkRect::MakeIWH(width, height);
	SkPictureRecorder recorder;
	SkiaScene scene(recorder.beginRecording(bounds), SkiaBackend::defaultFont(), strokeScale);
	draw(scene);
	const sk_sp<SkPicture> picture = recorder.finishRecordingAsPicture();

	return [picture, bounds](int width, int height, double zoom, double left, double top,
	                         unsigned char* outRgb) {
		sk_sp<SkSurface> surface = SkiaBackend::rasterSurface(width, height);
		if (!surface || !picture) return false;
		SkCanvas* canvas = surface->getCanvas();
		canvas->clear(SK_ColorGRAY);
		canvas->scale((float)zoom, (float)zoom);
		canvas->translate((float)-left, (float)-top);
		canvas->clipRect(bounds);
		canvas->drawColor(SK_ColorWHITE);
		canvas->drawPicture(picture);
		return readRGB(surface.get(), width, height, outRgb);
	};
}

bool skiaRenderToPng(const char* path, int width, int height,
                     const std::function<void(Scene&)>& draw) {
	sk_sp<SkSurface> surface = SkiaBackend::rasterSurface(width, height);
	if (!surface) return false;
	surface->getCanvas()->clear(SK_ColorWHITE);

	SkiaScene scene(surface->getCanvas(), SkiaBackend::defaultFont());
	draw(scene);

	sk_sp<SkImage> image = surface->makeImageSnapshot();
	if (!image) return false;
	SkPixmap pixmap;
	if (!image->peekPixels(&pixmap)) return false;
	SkFILEWStream out(path);
	if (!out.isValid()) return false;
	return SkPngEncoder::Encode(&out, pixmap, SkPngEncoder::Options{});
}

// One frame's drawing target, and how it reaches the screen.
//
// Normally that is the window's own framebuffer through Ganesh, and presenting
// is a flush. When the graphics driver cannot carry Ganesh, the same frame is
// drawn into a CPU image and copied into the window instead. Callers draw the
// same way for both, which is the point: the fallback is not a second renderer,
// it is the same renderer with a different way out.
class WindowFrame {
public:
	WindowFrame(SkiaBackend& backend, int width, int height, int fboId)
			: fWidth(width), fHeight(height) {
		fSurface = backend.windowSurface(width, height, fboId);
		if (fSurface) {
			fCtx = backend.context();
			// The GL context belongs to one canvas now, but it is still shared
			// with wx and with the processor fallback below, both of which set GL
			// state behind Skia's back. Invalidate Skia's cached GL state each
			// frame or stale bindings corrupt the render (flashing, stretched
			// glyphs from a wrong texture/transform).
			if (fCtx) fCtx->resetContext();
			return;
		}
		fSurface = SkiaBackend::rasterSurface(width, height);
	}

	bool valid() const { return fSurface != nullptr; }
	SkSurface* surface() { return fSurface.get(); }
	SkCanvas* canvas() { return fSurface->getCanvas(); }

	bool present() {
		if (fCtx) {
			// Flush the recorded work to GL; the caller does the SwapBuffers.
			fCtx->flushAndSubmit();
			return true;
		}
		// Read the CPU image out bottom-up, the order OpenGL wants it, and copy
		// it into the window with the one drawing call every driver has.
		// The buffers are kept between frames: this runs on every repaint, and a
		// full-window image is megabytes, so allocating a pair each time would
		// add churn to the one path that is already the slow one.
		static std::vector<unsigned char> src, dst;
		SkImageInfo info = SkImageInfo::Make(fWidth, fHeight, kRGB_888x_SkColorType,
		                                     kUnpremul_SkAlphaType);
		const size_t srcRow = (size_t)fWidth * 4;
		const size_t dstRow = (size_t)fWidth * 3;
		src.resize((size_t)fHeight * srcRow);
		dst.resize((size_t)fHeight * dstRow);
		if (!fSurface->readPixels(info, src.data(), srcRow, 0, 0)) return false;

		for (int y = 0; y < fHeight; y++) {
			const unsigned char* s = src.data() + (size_t)y * srcRow;
			unsigned char* d = dst.data() + (size_t)(fHeight - 1 - y) * dstRow;
			for (int x = 0; x < fWidth; x++) {
				d[x * 3 + 0] = s[x * 4 + 0];
				d[x * 3 + 1] = s[x * 4 + 1];
				d[x * 3 + 2] = s[x * 4 + 2];
			}
		}
		presentRGB(fWidth, fHeight, dst.data());
		return true;
	}

private:
	int fWidth, fHeight;
	sk_sp<SkSurface> fSurface;
	GrDirectContext* fCtx = nullptr;   // null on the CPU path
};

bool skiaRenderWindow(SkiaBackend& backend, int width, int height, int fboId,
                      const std::function<void(Scene&)>& draw, float strokeScale) {
	WindowFrame frame(backend, width, height, fboId);
	if (!frame.valid()) return false;
	SkCanvas* canvas = frame.canvas();
	canvas->clear(SK_ColorWHITE);
	SkiaScene scene(canvas, SkiaBackend::defaultFont(), strokeScale);
	draw(scene);
	return frame.present();
}

bool SkiaBackend::minimapCacheHit(unsigned long long key, int w, int h) const {
	return fMinimapCache && fMinimapKey == key && fMinimapW == w && fMinimapH == h;
}

SkImage* SkiaBackend::minimapCacheImage() const { return fMinimapCache.get(); }

void SkiaBackend::setMinimapCache(sk_sp<SkImage> img, unsigned long long key,
                                  int w, int h) {
	fMinimapCache = img;
	fMinimapKey = key;
	fMinimapW = w;
	fMinimapH = h;
}

bool SkiaBackend::sceneCacheHit(unsigned long long key) const {
	return fScenePicture && fSceneKey == key;
}

SkPicture* SkiaBackend::sceneCachePicture() const { return fScenePicture.get(); }

void SkiaBackend::setSceneCache(sk_sp<SkPicture> pic, unsigned long long key) {
	fScenePicture = pic;
	fSceneKey = key;
}

bool skiaRenderWindowScene(SkiaBackend& backend, int width, int height, int fboId,
                           unsigned long long sceneKey,
                           const Transform& camera,
                           const std::function<void(Scene&)>& drawGrid,
                           const std::function<void(Scene&)>& drawScene,
                           const std::function<void(Scene&)>& drawOverlay) {
	WindowFrame frame(backend, width, height, fboId);
	if (!frame.valid()) return false;
	SkCanvas* canvas = frame.canvas();
	canvas->clear(SK_ColorWHITE);

	// Grid: camera-dependent (fills the viewport), so drawn live every frame.
	{
		SkiaScene grid(canvas, SkiaBackend::defaultFont());
		drawGrid(grid);
	}

	// Circuit: recorded once in world coords and reused until the content or the
	// camera SCALE changes. Key on the scale so device-pixel stroke widths, which
	// bake into the picture, stay correct; a pure pan keeps the scale and just
	// replays under a new translation.
	unsigned long long key = (sceneKey * 1099511628211ULL) ^
	                         (unsigned long long)(camera.a * 4096.0f);
	if (!backend.sceneCacheHit(key)) {
		SkPictureRecorder rec;
		SkCanvas* pc = rec.beginRecording(SkRect::MakeLTRB(-1e6f, -1e6f, 1e6f, 1e6f));
		// Bake the camera's scale (and y-flip) into the picture; translation is
		// applied at replay, so panning doesn't invalidate it.
		pc->scale(camera.a, camera.d);
		SkiaScene scene(pc, SkiaBackend::defaultFont());
		drawScene(scene);   // wires + gates; must not setViewport
		backend.setSceneCache(rec.finishRecordingAsPicture(), key);
	}
	// The grid left the canvas matrix at the full camera; replay the picture (which
	// already bakes the scale) under just the translation, so the net is the full
	// camera again.
	canvas->save();
	canvas->setMatrix(SkMatrix::Translate(camera.e, camera.f));
	canvas->drawPicture(backend.sceneCachePicture());
	canvas->restore();

	// Interactive overlays, drawn live on top of the replayed picture (not cached,
	// not part of sceneKey) so a mouse move doesn't invalidate the circuit picture.
	if (drawOverlay) {
		SkiaScene overlay(canvas, SkiaBackend::defaultFont());
		drawOverlay(overlay);
	}

	return frame.present();
}

bool skiaRenderWindowCached(SkiaBackend& backend, int width, int height, int fboId,
                            unsigned long long contentKey,
                            const std::function<void(Scene&)>& drawStatic,
                            const std::function<void(Scene&)>& drawOverlay,
                            float strokeScale) {
	WindowFrame frame(backend, width, height, fboId);
	if (!frame.valid()) return false;
	SkCanvas* canvas = frame.canvas();
	canvas->clear(SK_ColorWHITE);

	if (backend.minimapCacheHit(contentKey, width, height)) {
		// Re-blit the cached circuit thumbnail (device space) -- no redraw.
		canvas->drawImage(backend.minimapCacheImage(), 0, 0,
		                  SkSamplingOptions{}, nullptr);
	} else {
		SkiaScene scene(canvas, SkiaBackend::defaultFont(), strokeScale);
		drawStatic(scene);
		// Snapshot the circuit layer (before the overlay) for reuse on pan.
		backend.setMinimapCache(frame.surface()->makeImageSnapshot(), contentKey,
		                        width, height);
	}
	// The moving overlay (viewport rectangle) is always redrawn on top.
	SkiaScene overlay(canvas, SkiaBackend::defaultFont(), strokeScale);
	drawOverlay(overlay);
	return frame.present();
}

bool skiaRenderToSvg(const char* path, int width, int height,
                     const std::function<void(Scene&)>& draw, float strokeScale) {
	SkFILEWStream out(path);
	if (!out.isValid()) return false;
	{
		// SkSVGCanvas streams the SVG as it draws and finalizes when the canvas
		// is destroyed, so scope it tightly around the draw.
		SkRect bounds = SkRect::MakeIWH(width, height);
		std::unique_ptr<SkCanvas> canvas = SkSVGCanvas::Make(bounds, &out);
		if (!canvas) return false;
		canvas->drawColor(SK_ColorWHITE);   // GL export ground is white
		SkiaScene scene(canvas.get(), SkiaBackend::defaultFont(), strokeScale);
		draw(scene);
	}
	return true;
}

bool skiaRenderToPdf(const char* path, int width, int height,
                     const std::function<void(Scene&)>& draw, float strokeScale) {
	SkFILEWStream out(path);
	if (!out.isValid()) return false;

	SkPDF::Metadata meta;
	meta.fTitle = "CedarLogic circuit";
	meta.fCreator = "CedarLogic";
	sk_sp<SkDocument> doc = SkPDF::MakeDocument(&out, meta);
	if (!doc) return false;

	SkCanvas* canvas = doc->beginPage((float)width, (float)height);
	canvas->clear(SK_ColorWHITE);
	SkiaScene scene(canvas, SkiaBackend::defaultFont(), strokeScale);
	draw(scene);
	doc->endPage();
	doc->close();
	return true;
}

float measuredTextWidth(const char* utf8, float pixelHeight) {
	if (!utf8 || !*utf8) return 0.0f;
	const SkFont* base = SkiaBackend::defaultFont();
	if (!base) return 0.0f;
	// Measure exactly the way SkiaScene::text draws: at kGlyphUnits, scaled down.
	SkFont f(*base);
	f.setSize(kGlyphUnits);
	f.setHinting(SkFontHinting::kNone);
	f.setLinearMetrics(true);
	const float w = (float)f.measureText(utf8, std::strlen(utf8),
	                                     SkTextEncoding::kUTF8);
	return w * (pixelHeight / kGlyphUnits);
}

float measuredTextHeight(float pixelHeight) {
	const SkFont* base = SkiaBackend::defaultFont();
	if (!base) return 0.0f;
	SkFont f(*base);
	f.setSize(kGlyphUnits);
	f.setHinting(SkFontHinting::kNone);
	f.setLinearMetrics(true);
	SkFontMetrics fm;
	f.getMetrics(&fm);
	// What SkiaScene::text actually covers: it hangs the text from the top of
	// the capitals, so the drawn box runs from there down past the descenders.
	const float capHeight = fm.fCapHeight > 0.0f ? fm.fCapHeight : -fm.fAscent;
	return (capHeight + fm.fDescent) * (pixelHeight / kGlyphUnits);
}

}  // namespace render
}  // namespace cl

#endif  // WITH_SKIA
