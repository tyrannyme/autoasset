#ifdef _WIN32
#include <stdint.h>
#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>
// after windows.h: it uses its types
#include <commdlg.h>
int studio_still(void) {
  BOOL animate = TRUE;
  return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0) && !animate;
}

static WCHAR selected[32768];
static int result;
static int folder_dialog(void) {
  HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
  if (FAILED(hr))
    return -2;
  IFileOpenDialog *dialog = NULL;
  IShellItem *item = NULL;
  PWSTR path = NULL;
  FILEOPENDIALOGOPTIONS opts;
  hr = CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER,
                        &IID_IFileOpenDialog, (void **)&dialog);
  if (SUCCEEDED(hr))
    hr = IFileOpenDialog_GetOptions(dialog, &opts);
  if (SUCCEEDED(hr))
    hr = IFileOpenDialog_SetOptions(dialog, opts | FOS_PICKFOLDERS |
        FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT);
  if (SUCCEEDED(hr))
    hr = IFileOpenDialog_Show(dialog, GetActiveWindow());
  if (SUCCEEDED(hr))
    hr = IFileOpenDialog_GetResult(dialog, &item);
  if (SUCCEEDED(hr))
    hr = IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &path);
  if (SUCCEEDED(hr) && wcscpy_s(selected, 32768, path))
    hr = E_FAIL;
  CoTaskMemFree(path);
  if (item) IShellItem_Release(item);
  if (dialog) IFileOpenDialog_Release(dialog);
  CoUninitialize();
  return SUCCEEDED(hr) ? 1 : hr == HRESULT_FROM_WIN32(ERROR_CANCELLED) ? -1 : -2;
}
int studio_portal(int save, const char *name, size_t n) {
  if (result || n > 4096)
    return 0;
  if (save == 2) {
    result = folder_dialog();
    return 1;
  }
  int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, (int)n,
                                   selected, 32767);
  selected[length] = 0;
  OPENFILENAMEW f = {.lStructSize = sizeof(f),
                     .hwndOwner = GetActiveWindow(),
                     .lpstrFile = selected,
                     .nMaxFile = 32768,
                     .Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                              (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST)};
  BOOL ok = save ? GetSaveFileNameW(&f) : GetOpenFileNameW(&f);
  result = ok ? 1 : (CommDlgExtendedError() ? -2 : -1);
  return 1;
}
int studio_result(char *dst, size_t cap) {
  int r = result;
  result = 0;
  if (r != 1)
    return r;
  int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, selected, -1, dst,
                              (int)cap, NULL, NULL);
  return n > 1 ? n - 1 : -2;
}
// Unpatched MSVC builds keep the file dialog and report unsupported window controls.
extern HWND studio_hwnd(uint64_t host);
HWND studio_no_hwnd(uint64_t host) { (void)host; return NULL; }
#pragma comment(linker, "/alternatename:studio_hwnd=studio_no_hwnd")
extern uint64_t blood_ui_toggle_fullscreen(uint64_t host);

int studio_window(uint64_t handle, int action) {
  if (!handle) return 0;
  HWND h = studio_hwnd(handle);
  if (!h || !IsWindow(h)) return 0;
  if (action == 20) return IsZoomed(h) != FALSE;
  if (action == 6) return blood_ui_toggle_fullscreen(handle) == 1;
  if (action == 3 || action == 4) {
    WPARAM cmd = action == 3 ? SC_MINIMIZE : IsZoomed(h) ? SC_RESTORE : SC_MAXIMIZE;
    return PostMessageW(h, WM_SYSCOMMAND, cmd, 0) != FALSE;
  }
  static const WPARAM edges[] = {HTLEFT, HTRIGHT, HTTOP, HTBOTTOM, HTTOPLEFT,
                                 HTTOPRIGHT, HTBOTTOMLEFT, HTBOTTOMRIGHT};
  if (action == 2) action = 17;
  if (action != 1 && (action < 10 || action > 17)) return 0;
  if (GetCapture() == h) ReleaseCapture();
  return PostMessageW(h, WM_NCLBUTTONDOWN, action == 1 ? HTCAPTION : edges[action-10],
                      GetMessagePos()) != FALSE;
}
#endif
