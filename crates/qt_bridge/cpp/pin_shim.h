#pragma once

#include <cstdint>

#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtGui/QImage>
#include <QtQml/QQmlImageProviderBase>
#include <QtQml/qqml.h>
#include <QtQuick/QQuickImageProvider>
#include <QtQuick/QQuickWindow>

// The product's thin C++ shim - and a shim is mandatory, because everything here
// is unreachable from Rust otherwise: QSurfaceFormat, QWindow::winId, the Win32
// extended styles and the QQuickImageProvider subclass. The M0 spike (spike/hello-cxxqt) proved this
// exact route against Qt 6.10.1 msvc2022_64, so nothing new is being attempted
// here - only the spike's harness turned into the thing it was measuring.
//
// Pixels travel one way: Rust renders a pin through falcon_core::pin, encodes it
// with the `image` crate (this repo bans QImage::save for product bitmaps) and
// hands the PNG over. Qt only ever *decodes*.

class QScreen;

/// QSurfaceFormat::setDefaultFormat with an 8-bit alpha buffer. Must run before
/// the first window or the pin windows come back with a black rectangle where
/// the transparent margin should be.
void enableAlphaBufferByDefault();

/// P213: `QGuiApplication::setWindowIcon` —— 全进程的默认窗口图标。必须在
/// `QGuiApplication` 存在之后调用（main.rs 里紧跟在 app 建起来之后）。
void falconshotApplyAppIcon();

/// P216: 把默认图标设到**此刻每一扇**顶层窗上（真的 WM_SETICON）。见
/// pin_shim.cpp 里同名函数头顶那段实测。
void falconshotApplyWindowIconsToAll();

/// Chain Qt's own message handler and keep a copy of what it was told. A QML
/// document that fails to compile reports through that handler, which a console
/// run otherwise never shows; without this, `--probe` can only see that no
/// window appeared.
void pinInstallMessageCapture();
/// Everything captured so far, newest last, at most 64 lines.
QString pinMessages();

/// P219（阶段 2）：系统里装着的每一族字体，`\u{1D}` 连着。字体下拉的候选出自
/// `QFontDatabase` —— 它是 C++ 一侧的东西，Rust 端没有等价物可问。字体族名里
/// 实际不会出现这一个控制字符，桥那一侧 `splitLine` 用的就是同一枚分隔符。
QString pinFontFamilies();

/// The rendered PNG of one pin, keyed by id. Replaces any previous frame.
void pinStoreFrame(std::int64_t id, const QByteArray &png);
/// A pin left the screen: drop its pixels rather than leak them.
void pinDropFrame(std::int64_t id);

/// Decode report for the stored frame - `--selftest` asserts on this string, so
/// the render → encode → store → decode round trip is checked without a screen.
QString pinSelfCheck(std::int64_t id);

/// One frozen monitor for the capture mask, as raw RGBA8.
///
/// A string key, not an id: `pinIdOf` reads anything it cannot parse as -1, so a
/// negative id is not addressable through the provider and a mask - which has no
/// id at all - cannot share the pin store. Two maps, one lookup order.
///
/// Raw rather than PNG-encoded because the QImage::save ban is about *product bitmaps*
/// (files, clipboard), and this is a texture crossing from one module to another
/// inside one process. Encoding 3072x1920 to PNG and back to feed the GPU is pure
/// cost on the path the 150 ms promise is about.
void maskStoreRaw(const QString &key, const QByteArray &rgba, std::int32_t width, std::int32_t height);
/// The mask is closed: release the frame, which for a 4K desktop is 24 MB.
void maskDropFrame(const QString &key);
/// `key=.. null=.. w=.. h=.. stores=..`, for `--selftest` to assert on.
QString maskSelfCheck(const QString &key);

/// Qt's own screen list in device-independent pixels. A `Window`'s `x`/`y`/`width`
/// are in that space, so a mask placed from the Win32 enumeration would land in
/// the wrong pixels on any monitor that is not at 100% - the geometry has to come
/// from Qt. Index 0 is whatever Qt ordered first.
std::int32_t pinScreenCount();
QString pinScreenName(std::int32_t index);
std::int32_t pinScreenX(std::int32_t index);
std::int32_t pinScreenY(std::int32_t index);
std::int32_t pinScreenW(std::int32_t index);
std::int32_t pinScreenH(std::int32_t index);
double pinScreenDevicePixelRatio(std::int32_t index);

/// One pixel of the stored frame as "r,g,b,a", or "oob". This is how §5.9.15's
/// alpha board and the transparent margin get asserted instead of eyeballed.
QString pinPixel(std::int64_t id, std::int32_t x, std::int32_t y);

/// The virtual desktop and the primary screen, in device pixels. §5.9.1's
/// "keep some of the pin on screen" needs real geometry, not a guess.
std::int32_t pinDesktopX();
std::int32_t pinDesktopY();
std::int32_t pinDesktopW();
std::int32_t pinDesktopH();
std::int32_t pinPrimaryX();
std::int32_t pinPrimaryY();
std::int32_t pinPrimaryW();
std::int32_t pinPrimaryH();
/// Device pixel ratio of the primary screen, so the physical↔logical conversion
/// in QML can be verified from the console instead of by eye.
double pinDevicePixelRatio();

/// The primary screen as Qt can produce it: `QScreen::grabWindow` with no window
/// id and no offset, returned as raw RGBA8. This is the fourth leg of the R13
/// matrix - the one that asks Qt's own backend rather than Win32 - and it is
/// decode-only in both directions: the bytes leave here as pixels, never as an
/// encoded product bitmap - the QImage::save ban reaches this far, too.
QByteArray pinScreenGrab();
/// What that grab actually produced, as `WxH dpr=R`. The size is reported rather
/// than assumed because the same call answers in logical pixels on some backends
/// and device pixels on others, and a matrix row has to say which it was.
QString pinScreenGrabInfo();

/// One line per top-level window: `hwnd=0x.. class=.. title=.. phys=x,y,w,h
/// visible=0/1`, the rect in *device* pixels from `GetWindowRect`. R13 has to
/// point `PrintWindow` at a window this process created, and it can only do that
/// from a handle - which the human-readable report below carries in a field
/// order that is a debugging aid, not a contract.
QString pinTopLevels();

/// The rect of the first visible `#32770` dialog *this process* owns, as
/// `x,y,w,h` in device pixels - the same walk `pinPushDialogButton` grades, so the
/// window the linkage hides pins behind is the window the click leg presses.
///
/// Empty is the honest answer to three different questions and the caller must not
/// guess between them: this Qt has not created the native window yet (measured at
/// roughly 400 ms after it marks the dialog visible), there is no dialog of ours on
/// the screen, or `GetWindowRect` failed. §5.5.11 步骤 3 reads a miss as "no rect",
/// which is its conservative arm - hide what is on screen - rather than as zero.
QString pinDialogRect();

/// Click the *default button* of the native file dialog this process is showing,
/// and report what was clicked. The reason is a hole in the gauge: until now it
/// called `accept()` on the dialog, which proves Qt can complete a dialog but not
/// that the dialog was ever on the screen - a `BM_CLICK` on the real 保存 button is
/// the same message the shell's own button sends, so `accepted` arrives through the
/// native path a user's click takes.
///
/// Answers a one-line description either way: what was found, what was clicked, and
/// whether the dialog is gone. `pinTopLevels` cannot serve this - it walks Qt's own
/// `topLevelWindows()`, and a native dialog is not one of them.
QString pinPushDialogButton();

/// className / visible / opacity / alphaBufferSize / hwnd / GWL_STYLE / GWL_EXSTYLE
/// for every top-level window. This is the evidence that frameless + alpha +
/// StaysOnTop actually landed on the native window.
QString pinWindowReport();

/// Quit the event loop after ms, so a probe run cannot hang a CI job.
void pinQuitAfter(std::int32_t ms);

/// Give the calling thread's event loop up to ms of turns. `hotkey::report` runs on the GUI
/// thread after `app.exec()` has already returned, so a row that waits there with a bare
/// sleep starves the very `interval: 0` QML Timer it is waiting for - which is what P176's
/// window census did for its whole 2000 ms ceiling before printing "absent". A wait that
/// pumps measures the same ceiling against a loop that can still answer. Qt 6 made
/// processEvents() return void, so this hands back nothing: whether the loop answered is read
/// from what the QML side pushed, not from a count of events. GUI thread only.
void pinPumpEvents(std::int32_t ms);

/// How many screen signals the §8.5 watch is connected to, live: `watchScreens()`
/// counts the pair it made for every screen present when it was armed plus the two
/// that watch the set itself, and a screen that arrives or leaves moves it again.
/// Zero means no watch was ever installed - the answer a run that never reached
/// `main.qml` gives, and the number a probe can read back to tell "the wiring is
/// there" from "the wiring fired".
std::int32_t pinScreenWatchConnections();

/// QGuiApplication::setQuitOnLastWindowClosed. A resident session has no window of
/// its own - §5.1's "无主窗口，一个托盘图标" root is an invisible `Item` - so the
/// only windows it ever has are the ones a capture flow borrows and hands back.
/// Qt's default ends the process when the last of them closes, which would take the
/// registered hot keys and the tray icon with it after one screenshot.
void pinSetQuitOnLastWindowClosed(bool on);

/// Installs the "falconshot" image provider on the engine that owns the window
/// QML passes in, and applies the native styles. Both are Q_INVOKABLE rather
/// than cxx functions because a QWindow* only exists on the C++ side of a QML
/// object.
class PinShim : public QObject
{
    Q_OBJECT
    QML_ELEMENT
public:
    explicit PinShim(QObject *parent = nullptr) : QObject(parent) {}

    /// 1 when the provider was added by this call, 0 when it was already there.
    Q_INVOKABLE int install(QQuickWindow *window);

    /// The three styles §5.9 asks a pin for. Qt already gives frameless and
    /// tool-window through Window.flags; WS_EX_TRANSPARENT is the one Qt has no
    /// property for, and topmost has to survive a SetWindowPos.
    Q_INVOKABLE void applyStyle(QQuickWindow *window, bool topmost, bool clickThrough);

    /// The same field dump as pinWindowReport(), for one window.
    Q_INVOKABLE QString describe(QQuickWindow *window);

    /// §8.5's watch. Connects the two application-level signals that say a screen
    /// came or went, then the per-screen signals of every screen Qt already knows
    /// about, and returns how many connections that took. Repeated calls make no
    /// more of them and answer 0: the watch is one per process, and a second set of
    /// connections would mean one screen change refitting the pins twice.
    ///
    /// Only the signals that move the valid area are on the list, because a
    /// connection here is an emission and an emission is a reload of every pin
    /// window. Qt also reports physical dpi, orientation and refresh rate changing;
    /// none of them moves a pixel of a pin, and `--probe` cannot tell a watch that
    /// fired from one that only heard something irrelevant.
    Q_INVOKABLE std::int32_t watchScreens();

signals:
    /// Something that moves the valid area changed: resolution, scaling, or the
    /// screen set itself. One signal for all of them because the answer is the same
    /// every time - ask Rust to refit, then re-read the geometry.
    void screensChanged();

private:
    int connectOneScreen(QScreen *screen);

    bool m_watching = false;
};

class PinImageProvider : public QQuickImageProvider
{
public:
    PinImageProvider();

    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};