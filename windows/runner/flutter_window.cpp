#include "flutter_window.h"

#include <optional>

#include "drop_target.h"
#include "flutter/generated_plugin_registrant.h"

FlutterWindow::FlutterWindow(const flutter::DartProject& project, bool start_hidden)
    : project_(project), start_hidden_(start_hidden) {}

FlutterWindow::~FlutterWindow() {}

bool FlutterWindow::OnCreate() {
  if (!Win32Window::OnCreate()) {
    return false;
  }

  RECT frame = GetClientArea();

  // The size here must match the window dimensions to avoid unnecessary surface
  // creation / destruction in the startup path.
  flutter_controller_ = std::make_unique<flutter::FlutterViewController>(
      frame.right - frame.left, frame.bottom - frame.top, project_);
  // Ensure that basic setup of the controller was successful.
  if (!flutter_controller_->engine() || !flutter_controller_->view()) {
    return false;
  }
  RegisterPlugins(flutter_controller_->engine());
  SetChildContent(flutter_controller_->view()->GetNativeWindow());
  drop_target_ = new DropTarget(flutter_controller_->engine()->messenger(),
                                flutter_controller_->view()->GetNativeWindow());

  if (!start_hidden_) {
    flutter_controller_->engine()->SetNextFrameCallback([&]() {
      this->Show();
    });
  }

  // Flutter can complete the first frame before the "show window" callback is
  // registered. The following call ensures a frame is pending to ensure the
  // window is shown. It is a no-op if the first frame hasn't completed yet.
  flutter_controller_->ForceRedraw();

  return true;
}

void FlutterWindow::OnDestroy() {
  if (drop_target_) {
    drop_target_->Revoke();
    drop_target_->Release();
    drop_target_ = nullptr;
  }
  if (flutter_controller_) {
    flutter_controller_ = nullptr;
  }

  Win32Window::OnDestroy();
}

LRESULT
FlutterWindow::MessageHandler(HWND hwnd, UINT const message,
                              WPARAM const wparam,
                              LPARAM const lparam) noexcept {
  // Give Flutter, including plugins, an opportunity to handle window messages.
  if (flutter_controller_) {
    std::optional<LRESULT> result =
        flutter_controller_->HandleTopLevelWindowProc(hwnd, message, wparam,
                                                      lparam);
    if (result) {
      return *result;
    }
  }

  switch (message) {
    case WM_FONTCHANGE:
      flutter_controller_->engine()->ReloadSystemFonts();
      break;

    // Flutter only pauses rendering once it considers every window hidden, but
    // it treats any resize as a window becoming visible, and never notices that
    // its child view is hidden along with this window. Without this, GIFs keep
    // animating in the background. Runs after the base handler, which resizes
    // the child view.
    case WM_SIZE:
    case WM_SHOWWINDOW: {
      const LRESULT handled =
          Win32Window::MessageHandler(hwnd, message, wparam, lparam);
      // WM_SHOWWINDOW arrives before the visibility actually changes.
      const bool visible =
          message == WM_SHOWWINDOW ? wparam != 0 : ::IsWindowVisible(hwnd) != 0;
      if (!visible && flutter_controller_) {
        for (HWND window : {hwnd, flutter_controller_->view()->GetNativeWindow()}) {
          flutter_controller_->engine()->ProcessExternalWindowMessage(
              window, WM_SHOWWINDOW, FALSE, 0);
        }
      }
      return handled;
    }
  }

  return Win32Window::MessageHandler(hwnd, message, wparam, lparam);
}
