/*
 * ElfMn1Toggle - Sony ELF-MN1 (SR Display MN) display disconnect/reconnect
 *
 * Lightweight Windows tray tool. Disconnecting the display in Windows puts
 * the ELF-MN1 into standby (backlight off); reconnecting restores the
 * previous extended-desktop configuration.
 *
 * Usage:
 *   ElfMn1Toggle.exe            start tray icon (or toggle if already running)
 *   ElfMn1Toggle.exe /toggle    toggle disconnect/reconnect
 *   ElfMn1Toggle.exe /off       disconnect
 *   ElfMn1Toggle.exe /on        reconnect (extended desktop)
 *   ElfMn1Toggle.exe /status    print status
 *   ElfMn1Toggle.exe /list      list displays Windows can see
 *   ElfMn1Toggle.exe /name:XYZ  match a different display name substring
 *
 * Build (MinGW-w64):
 *   x86_64-w64-mingw32-windres ElfMn1Toggle.rc -O coff -o ElfMn1Toggle.res
 *   x86_64-w64-mingw32-gcc -O2 -s -mwindows -municode -o ElfMn1Toggle.exe \
 *       ElfMn1Toggle.c ElfMn1Toggle.res -luser32 -lshell32 -lcomctl32
 */

#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef SDC_TOPOLOGY_SUPPLIED
#define SDC_TOPOLOGY_SUPPLIED 0x00000010
#endif

#define APP_NAME      L"ElfMn1Toggle"
#define APP_TITLE     L"ELF-MN1 切断/再接続"
#define WM_TRAYICON   (WM_APP + 1)
#define WM_TOGGLE_REQ (WM_APP + 2)
#define IDM_TOGGLE    1001
#define IDM_OFF       1002
#define IDM_ON        1003
#define IDM_STATUS    1004
#define IDM_LIST      1005
#define IDM_EXIT      1006

static WCHAR g_nameOverride[128] = L"";
static HWND  g_hwnd = NULL;
static NOTIFYICONDATAW g_nid;
static UINT  g_taskbarCreated = 0;

/* ------------------------------------------------------------------ */
/* small helpers                                                       */
/* ------------------------------------------------------------------ */

static void app_data_dir(WCHAR *buf, size_t cch)
{
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, (DWORD)cch);
    if (n == 0 || n >= cch) {
        wcscpy_s(buf, cch, L".");
        return;
    }
    wcscat_s(buf, cch, L"\\" APP_NAME);
    CreateDirectoryW(buf, NULL);
}

static void log_msg(const WCHAR *fmt, ...)
{
    WCHAR dir[MAX_PATH], path[MAX_PATH], msg[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(msg, _countof(msg), _TRUNCATE, fmt, ap);
    va_end(ap);

    app_data_dir(dir, _countof(dir));
    swprintf_s(path, _countof(path), L"%s\\log.txt", dir);
    FILE *f = NULL;
    if (_wfopen_s(&f, path, L"a, ccs=UTF-8") == 0 && f) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        fwprintf(f, L"%04d-%02d-%02d %02d:%02d:%02d  %s\n",
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, msg);
        fclose(f);
    }
}

static BOOL contains_ci(const WCHAR *hay, const WCHAR *needle)
{
    if (!hay || !needle || !*needle) return FALSE;
    size_t hn = wcslen(hay), nn = wcslen(needle);
    if (nn > hn) return FALSE;
    for (size_t i = 0; i + nn <= hn; i++) {
        if (_wcsnicmp(hay + i, needle, nn) == 0) return TRUE;
    }
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* CCD (Connecting and Configuring Displays) wrappers                  */
/* ------------------------------------------------------------------ */

typedef struct {
    DISPLAYCONFIG_PATH_INFO *paths;
    UINT32 numPaths;
    DISPLAYCONFIG_MODE_INFO *modes;
    UINT32 numModes;
} DisplayConfig;

static void free_config(DisplayConfig *c)
{
    free(c->paths);
    free(c->modes);
    memset(c, 0, sizeof(*c));
}

static LONG query_config(UINT32 flags, DisplayConfig *out)
{
    memset(out, 0, sizeof(*out));
    for (int attempt = 0; attempt < 4; attempt++) {
        UINT32 numPaths = 0, numModes = 0;
        LONG rc = GetDisplayConfigBufferSizes(flags, &numPaths, &numModes);
        if (rc != ERROR_SUCCESS) return rc;
        out->paths = (DISPLAYCONFIG_PATH_INFO *)calloc(numPaths ? numPaths : 1,
                                                       sizeof(DISPLAYCONFIG_PATH_INFO));
        out->modes = (DISPLAYCONFIG_MODE_INFO *)calloc(numModes ? numModes : 1,
                                                       sizeof(DISPLAYCONFIG_MODE_INFO));
        if (!out->paths || !out->modes) { free_config(out); return ERROR_OUTOFMEMORY; }
        out->numPaths = numPaths;
        out->numModes = numModes;
        rc = QueryDisplayConfig(flags, &out->numPaths, out->paths,
                                &out->numModes, out->modes, NULL);
        if (rc == ERROR_SUCCESS) return rc;
        free_config(out);
        if (rc != ERROR_INSUFFICIENT_BUFFER) return rc;
        Sleep(100);
    }
    return ERROR_INSUFFICIENT_BUFFER;
}

static BOOL target_name(const DISPLAYCONFIG_PATH_INFO *path,
                        WCHAR *name, size_t nameCch,
                        WCHAR *devPath, size_t devPathCch)
{
    DISPLAYCONFIG_TARGET_DEVICE_NAME t;
    memset(&t, 0, sizeof(t));
    t.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
    t.header.size = sizeof(t);
    t.header.adapterId = path->targetInfo.adapterId;
    t.header.id = path->targetInfo.id;
    if (name && nameCch) name[0] = L'\0';
    if (devPath && devPathCch) devPath[0] = L'\0';
    if (DisplayConfigGetDeviceInfo(&t.header) != ERROR_SUCCESS) return FALSE;
    if (name && nameCch) wcsncpy_s(name, nameCch, t.monitorFriendlyDeviceName, _TRUNCATE);
    if (devPath && devPathCch) wcsncpy_s(devPath, devPathCch, t.monitorDevicePath, _TRUNCATE);
    return TRUE;
}

static BOOL is_elf_path(const DISPLAYCONFIG_PATH_INFO *path)
{
    WCHAR name[64], devPath[128];
    if (!target_name(path, name, _countof(name), devPath, _countof(devPath)))
        return FALSE;
    if (g_nameOverride[0])
        return contains_ci(name, g_nameOverride) || contains_ci(devPath, g_nameOverride);
    return contains_ci(name, L"SR Display MN") ||
           contains_ci(name, L"ELF-MN1") ||
           contains_ci(name, L"ELF MN1") ||
           contains_ci(devPath, L"ELF-MN1");
}

/* Returns: 1 = active, 0 = present but disconnected, -1 = not found, -2 = error */
static int elf_status(void)
{
    DisplayConfig c;
    if (query_config(QDC_ALL_PATHS, &c) != ERROR_SUCCESS) return -2;
    int result = -1;
    for (UINT32 i = 0; i < c.numPaths; i++) {
        if (!c.paths[i].targetInfo.targetAvailable) continue;
        if (!is_elf_path(&c.paths[i])) continue;
        if (c.paths[i].flags & DISPLAYCONFIG_PATH_ACTIVE) { result = 1; break; }
        result = 0;
    }
    free_config(&c);
    return result;
}

static BOOL wait_status(int want, int timeoutMs)
{
    int waited = 0;
    while (waited <= timeoutMs) {
        if (elf_status() == want) return TRUE;
        Sleep(150);
        waited += 150;
    }
    return elf_status() == want;
}

/* ------------------------------------------------------------------ */
/* save / restore the exact configuration from before disconnecting    */
/* ------------------------------------------------------------------ */

#define STATE_MAGIC 0x314E4D45 /* "EMN1" */
typedef struct {
    DWORD magic;
    DWORD version;
    UINT32 numPaths;
    UINT32 numModes;
} StateHeader;

static void state_path(WCHAR *buf, size_t cch)
{
    WCHAR dir[MAX_PATH];
    app_data_dir(dir, _countof(dir));
    swprintf_s(buf, cch, L"%s\\state.bin", dir);
}

static BOOL save_state(const DisplayConfig *c)
{
    WCHAR path[MAX_PATH];
    state_path(path, _countof(path));
    FILE *f = NULL;
    if (_wfopen_s(&f, path, L"wb") != 0 || !f) return FALSE;
    StateHeader h = { STATE_MAGIC, 1, c->numPaths, c->numModes };
    BOOL ok = fwrite(&h, sizeof(h), 1, f) == 1 &&
              fwrite(c->paths, sizeof(DISPLAYCONFIG_PATH_INFO), c->numPaths, f) == c->numPaths &&
              fwrite(c->modes, sizeof(DISPLAYCONFIG_MODE_INFO), c->numModes, f) == c->numModes;
    fclose(f);
    return ok;
}

static BOOL load_state(DisplayConfig *c)
{
    memset(c, 0, sizeof(*c));
    WCHAR path[MAX_PATH];
    state_path(path, _countof(path));
    FILE *f = NULL;
    if (_wfopen_s(&f, path, L"rb") != 0 || !f) return FALSE;
    StateHeader h;
    BOOL ok = fread(&h, sizeof(h), 1, f) == 1 &&
              h.magic == STATE_MAGIC && h.version == 1 &&
              h.numPaths > 0 && h.numPaths < 64 && h.numModes < 256;
    if (ok) {
        c->numPaths = h.numPaths;
        c->numModes = h.numModes;
        c->paths = (DISPLAYCONFIG_PATH_INFO *)calloc(c->numPaths, sizeof(DISPLAYCONFIG_PATH_INFO));
        c->modes = (DISPLAYCONFIG_MODE_INFO *)calloc(c->numModes ? c->numModes : 1,
                                                     sizeof(DISPLAYCONFIG_MODE_INFO));
        ok = c->paths && c->modes &&
             fread(c->paths, sizeof(DISPLAYCONFIG_PATH_INFO), c->numPaths, f) == c->numPaths &&
             fread(c->modes, sizeof(DISPLAYCONFIG_MODE_INFO), c->numModes, f) == c->numModes;
    }
    fclose(f);
    if (!ok) free_config(c);
    return ok;
}

/* ------------------------------------------------------------------ */
/* disconnect / reconnect                                              */
/* ------------------------------------------------------------------ */

static LONG apply_supplied(DisplayConfig *c, UINT32 extraFlags)
{
    return SetDisplayConfig(c->numPaths, c->paths, c->numModes, c->modes,
                            SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG |
                            SDC_ALLOW_CHANGES | extraFlags);
}

/* Build a config containing only the non-ELF paths, modes remapped. */
static BOOL build_without_elf(const DisplayConfig *src, DisplayConfig *dst)
{
    memset(dst, 0, sizeof(*dst));
    dst->paths = (DISPLAYCONFIG_PATH_INFO *)calloc(src->numPaths, sizeof(DISPLAYCONFIG_PATH_INFO));
    dst->modes = (DISPLAYCONFIG_MODE_INFO *)calloc(src->numModes ? src->numModes : 1,
                                                   sizeof(DISPLAYCONFIG_MODE_INFO));
    if (!dst->paths || !dst->modes) { free_config(dst); return FALSE; }

    UINT32 *modeMap = (UINT32 *)malloc(sizeof(UINT32) * (src->numModes ? src->numModes : 1));
    if (!modeMap) { free_config(dst); return FALSE; }
    for (UINT32 i = 0; i < src->numModes; i++) modeMap[i] = (UINT32)-1;

    for (UINT32 i = 0; i < src->numPaths; i++) {
        if (is_elf_path(&src->paths[i])) continue;
        DISPLAYCONFIG_PATH_INFO p = src->paths[i];
        UINT32 idx[2] = { p.sourceInfo.modeInfoIdx, p.targetInfo.modeInfoIdx };
        UINT32 *dstIdx[2] = { &p.sourceInfo.modeInfoIdx, &p.targetInfo.modeInfoIdx };
        for (int k = 0; k < 2; k++) {
            if (idx[k] == DISPLAYCONFIG_PATH_MODE_IDX_INVALID || idx[k] >= src->numModes) {
                *dstIdx[k] = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
            } else {
                if (modeMap[idx[k]] == (UINT32)-1) {
                    modeMap[idx[k]] = dst->numModes;
                    dst->modes[dst->numModes++] = src->modes[idx[k]];
                }
                *dstIdx[k] = modeMap[idx[k]];
            }
        }
        dst->paths[dst->numPaths++] = p;
    }
    free(modeMap);
    return dst->numPaths > 0;
}

static BOOL do_disconnect(WCHAR *err, size_t errCch)
{
    int st = elf_status();
    if (st == 0) return TRUE; /* already disconnected */
    if (st == -1) {
        swprintf_s(err, errCch, L"ELF-MN1 (SR Display MN) が見つかりません。/list で表示名を確認してください。");
        return FALSE;
    }
    if (st < 0) {
        swprintf_s(err, errCch, L"ディスプレイ構成を取得できませんでした。");
        return FALSE;
    }

    DisplayConfig active;
    LONG rc = query_config(QDC_ONLY_ACTIVE_PATHS, &active);
    if (rc != ERROR_SUCCESS) {
        swprintf_s(err, errCch, L"QueryDisplayConfig に失敗しました (error %ld)。", rc);
        return FALSE;
    }

    UINT32 elfCount = 0;
    for (UINT32 i = 0; i < active.numPaths; i++)
        if (is_elf_path(&active.paths[i])) elfCount++;
    if (elfCount == 0 || elfCount >= active.numPaths) {
        swprintf_s(err, errCch, L"ELF-MN1 が唯一の有効なディスプレイのため切断しません。");
        free_config(&active);
        return FALSE;
    }

    save_state(&active); /* exact restore point for reconnect */

    /* Strategy 1: mark ELF paths inactive in the supplied config. */
    for (int strategy = 0; strategy < 3; strategy++) {
        DisplayConfig work;
        memset(&work, 0, sizeof(work));
        if (strategy < 2) {
            work.numPaths = active.numPaths;
            work.numModes = active.numModes;
            work.paths = (DISPLAYCONFIG_PATH_INFO *)malloc(sizeof(DISPLAYCONFIG_PATH_INFO) * work.numPaths);
            work.modes = (DISPLAYCONFIG_MODE_INFO *)malloc(sizeof(DISPLAYCONFIG_MODE_INFO) * (work.numModes ? work.numModes : 1));
            if (!work.paths || !work.modes) { free_config(&work); continue; }
            memcpy(work.paths, active.paths, sizeof(DISPLAYCONFIG_PATH_INFO) * work.numPaths);
            memcpy(work.modes, active.modes, sizeof(DISPLAYCONFIG_MODE_INFO) * work.numModes);
            for (UINT32 i = 0; i < work.numPaths; i++)
                if (is_elf_path(&work.paths[i]))
                    work.paths[i].flags &= ~DISPLAYCONFIG_PATH_ACTIVE;
        } else {
            if (!build_without_elf(&active, &work)) continue;
        }

        rc = apply_supplied(&work, strategy == 1 ? SDC_SAVE_TO_DATABASE : 0);
        log_msg(L"disconnect strategy %d -> SetDisplayConfig %ld", strategy + 1, rc);
        free_config(&work);
        if (rc == ERROR_SUCCESS && wait_status(0, 2000)) {
            free_config(&active);
            log_msg(L"disconnected");
            return TRUE;
        }
        Sleep(300);
    }

    free_config(&active);
    swprintf_s(err, errCch, L"切断に失敗しました (error %ld)。log.txt を確認してください。", rc);
    return FALSE;
}

static BOOL do_reconnect(WCHAR *err, size_t errCch)
{
    int st = elf_status();
    if (st == 1) return TRUE; /* already connected */
    if (st == -1) {
        swprintf_s(err, errCch, L"ELF-MN1 (SR Display MN) が見つかりません。ケーブルと電源を確認してください。");
        return FALSE;
    }

    /* Strategy 1: restore the exact config saved at disconnect time. */
    DisplayConfig saved;
    if (load_state(&saved)) {
        LONG rc = apply_supplied(&saved, 0);
        log_msg(L"reconnect restore-saved -> SetDisplayConfig %ld", rc);
        free_config(&saved);
        if (rc == ERROR_SUCCESS && wait_status(1, 2500)) {
            log_msg(L"reconnected (saved config)");
            return TRUE;
        }
        Sleep(300);
    }

    /* Strategy 2: let Windows apply the extended topology from its database. */
    LONG rc = SetDisplayConfig(0, NULL, 0, NULL, SDC_APPLY | SDC_TOPOLOGY_EXTEND);
    log_msg(L"reconnect topology-extend -> SetDisplayConfig %ld", rc);
    if (rc == ERROR_SUCCESS && wait_status(1, 2500)) {
        log_msg(L"reconnected (topology extend)");
        return TRUE;
    }
    Sleep(300);

    /* Strategy 3: try activating each candidate ELF path from all paths. */
    DisplayConfig all;
    if (query_config(QDC_ALL_PATHS, &all) == ERROR_SUCCESS) {
        for (UINT32 i = 0; i < all.numPaths; i++) {
            if (!all.paths[i].targetInfo.targetAvailable) continue;
            if (all.paths[i].flags & DISPLAYCONFIG_PATH_ACTIVE) continue;
            if (!is_elf_path(&all.paths[i])) continue;

            DisplayConfig work;
            work.numPaths = all.numPaths;
            work.numModes = all.numModes;
            work.paths = (DISPLAYCONFIG_PATH_INFO *)malloc(sizeof(DISPLAYCONFIG_PATH_INFO) * work.numPaths);
            work.modes = (DISPLAYCONFIG_MODE_INFO *)malloc(sizeof(DISPLAYCONFIG_MODE_INFO) * (work.numModes ? work.numModes : 1));
            if (!work.paths || !work.modes) { free_config(&work); break; }
            memcpy(work.paths, all.paths, sizeof(DISPLAYCONFIG_PATH_INFO) * work.numPaths);
            memcpy(work.modes, all.modes, sizeof(DISPLAYCONFIG_MODE_INFO) * work.numModes);

            work.paths[i].flags |= DISPLAYCONFIG_PATH_ACTIVE;
            work.paths[i].sourceInfo.statusFlags |= DISPLAYCONFIG_SOURCE_IN_USE;
            work.paths[i].targetInfo.statusFlags |= DISPLAYCONFIG_TARGET_IN_USE;
            work.paths[i].sourceInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
            work.paths[i].targetInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;

            rc = SetDisplayConfig(work.numPaths, work.paths, work.numModes, work.modes,
                                  SDC_VALIDATE | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES);
            if (rc == ERROR_SUCCESS) {
                rc = apply_supplied(&work, SDC_SAVE_TO_DATABASE);
                log_msg(L"reconnect candidate path %u -> SetDisplayConfig %ld", i, rc);
                free_config(&work);
                if (rc == ERROR_SUCCESS && wait_status(1, 2500)) {
                    free_config(&all);
                    log_msg(L"reconnected (candidate path)");
                    return TRUE;
                }
            } else {
                free_config(&work);
            }
        }
        free_config(&all);
    }

    swprintf_s(err, errCch, L"再接続に失敗しました (error %ld)。Windowsの設定 > システム > ディスプレイ で「表示画面を拡張する」を選んでみてください。", rc);
    return FALSE;
}

static BOOL do_toggle(WCHAR *err, size_t errCch, BOOL *nowConnected)
{
    int st = elf_status();
    if (st == 1) {
        BOOL ok = do_disconnect(err, errCch);
        if (nowConnected) *nowConnected = !ok;
        return ok;
    }
    BOOL ok = do_reconnect(err, errCch);
    if (nowConnected) *nowConnected = ok;
    return ok;
}

/* ------------------------------------------------------------------ */
/* tray UI                                                             */
/* ------------------------------------------------------------------ */

static void balloon(const WCHAR *title, const WCHAR *text, DWORD icon)
{
    g_nid.uFlags = NIF_INFO;
    wcsncpy_s(g_nid.szInfoTitle, _countof(g_nid.szInfoTitle), title, _TRUNCATE);
    wcsncpy_s(g_nid.szInfo, _countof(g_nid.szInfo), text, _TRUNCATE);
    g_nid.dwInfoFlags = icon;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
}

static void update_tip(void)
{
    int st = elf_status();
    const WCHAR *s = (st == 1) ? L"接続中（ダブルクリックで切断）"
                   : (st == 0) ? L"切断中・待機状態（ダブルクリックで再接続）"
                   : L"ELF-MN1 が見つかりません";
    swprintf_s(g_nid.szTip, _countof(g_nid.szTip), L"%s - %s", APP_TITLE, s);
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static void tray_action(int id)
{
    WCHAR err[512] = L"";
    BOOL ok = FALSE, nowConnected = FALSE;
    switch (id) {
    case IDM_TOGGLE:
        ok = do_toggle(err, _countof(err), &nowConnected);
        if (ok) balloon(APP_TITLE, nowConnected ? L"ELF-MN1 を再接続しました（拡張モード）。" : L"ELF-MN1 を切断しました。待機状態に入ります。", NIIF_INFO);
        break;
    case IDM_OFF:
        ok = do_disconnect(err, _countof(err));
        if (ok) balloon(APP_TITLE, L"ELF-MN1 を切断しました。待機状態に入ります。", NIIF_INFO);
        break;
    case IDM_ON:
        ok = do_reconnect(err, _countof(err));
        if (ok) balloon(APP_TITLE, L"ELF-MN1 を再接続しました（拡張モード）。", NIIF_INFO);
        break;
    case IDM_STATUS: {
        int st = elf_status();
        MessageBoxW(NULL,
                    st == 1 ? L"ELF-MN1 は接続中です。" :
                    st == 0 ? L"ELF-MN1 は切断中です（待機状態）。" :
                              L"ELF-MN1 が見つかりません。",
                    APP_TITLE, MB_OK | MB_ICONINFORMATION);
        update_tip();
        return;
    }
    case IDM_LIST: {
        /* Reuse the CLI listing in a message box via a temp buffer. */
        DisplayConfig c;
        WCHAR buf[4096] = L"";
        if (query_config(QDC_ALL_PATHS, &c) == ERROR_SUCCESS) {
            for (UINT32 i = 0; i < c.numPaths; i++) {
                if (!c.paths[i].targetInfo.targetAvailable) continue;
                WCHAR name[64];
                target_name(&c.paths[i], name, _countof(name), NULL, 0);
                WCHAR line[192];
                swprintf_s(line, _countof(line), L"%s  [%s]%s\n",
                           name[0] ? name : L"(名前なし)",
                           (c.paths[i].flags & DISPLAYCONFIG_PATH_ACTIVE) ? L"有効" : L"無効",
                           is_elf_path(&c.paths[i]) ? L"  <- ELF-MN1" : L"");
                if (!contains_ci(buf, line)) wcscat_s(buf, _countof(buf), line);
            }
            free_config(&c);
        }
        MessageBoxW(NULL, buf[0] ? buf : L"ディスプレイが見つかりません。", APP_TITLE,
                    MB_OK | MB_ICONINFORMATION);
        return;
    }
    default:
        return;
    }
    if (!ok) balloon(APP_TITLE, err[0] ? err : L"操作に失敗しました。", NIIF_ERROR);
    update_tip();
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (g_taskbarCreated && msg == g_taskbarCreated) {
        /* Explorer restarted: re-add the tray icon. */
        g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        Shell_NotifyIconW(NIM_ADD, &g_nid);
        update_tip();
        return 0;
    }
    switch (msg) {
    case WM_TRAYICON:
        if (lp == WM_LBUTTONDBLCLK) {
            tray_action(IDM_TOGGLE);
        } else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) {
            int st = elf_status();
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, IDM_TOGGLE,
                        st == 1 ? L"切断する（待機状態へ）" : L"再接続する（拡張モード）");
            AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
            AppendMenuW(menu, MF_STRING | (st == 1 ? 0 : MF_GRAYED), IDM_OFF, L"切断");
            AppendMenuW(menu, MF_STRING | (st == 0 ? 0 : MF_GRAYED), IDM_ON, L"再接続（拡張）");
            AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
            AppendMenuW(menu, MF_STRING, IDM_STATUS, L"状態");
            AppendMenuW(menu, MF_STRING, IDM_LIST, L"ディスプレイ一覧");
            AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
            AppendMenuW(menu, MF_STRING, IDM_EXIT, L"終了");
            POINT pt;
            GetCursorPos(&pt);
            SetForegroundWindow(hwnd);
            TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
            DestroyMenu(menu);
        }
        return 0;
    case WM_TOGGLE_REQ:
        tray_action(IDM_TOGGLE);
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == IDM_EXIT) {
            Shell_NotifyIconW(NIM_DELETE, &g_nid);
            DestroyWindow(hwnd);
        } else {
            tray_action((int)LOWORD(wp));
        }
        return 0;
    case WM_DISPLAYCHANGE:
        update_tip();
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static int run_tray(void)
{
    HANDLE mutex = CreateMutexW(NULL, TRUE, L"Local\\" APP_NAME L"_Tray");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        /* Already running: a second double-click toggles. */
        HWND existing = FindWindowExW(HWND_MESSAGE, NULL, APP_NAME L"_Window", NULL);
        if (existing) PostMessageW(existing, WM_TOGGLE_REQ, 0, 0);
        return 0;
    }

    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = APP_NAME L"_Window";
    RegisterClassW(&wc);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    g_hwnd = CreateWindowExW(0, wc.lpszClassName, APP_TITLE, 0,
                             0, 0, 0, 0, HWND_MESSAGE, NULL, wc.hInstance, NULL);
    if (!g_hwnd) return 1;

    memset(&g_nid, 0, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = LoadIconW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1));
    if (!g_nid.hIcon) g_nid.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    swprintf_s(g_nid.szTip, _countof(g_nid.szTip), L"%s", APP_TITLE);
    Shell_NotifyIconW(NIM_ADD, &g_nid);
    update_tip();
    balloon(APP_TITLE, L"トレイに常駐しました。ダブルクリックで切断/再接続、右クリックでメニューです。", NIIF_INFO);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (mutex) CloseHandle(mutex);
    return 0;
}

/* ------------------------------------------------------------------ */
/* CLI                                                                 */
/* ------------------------------------------------------------------ */

static void console_init(void)
{
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
    FILE *f;
    freopen_s(&f, "CONOUT$", "w", stdout);
    freopen_s(&f, "CONOUT$", "w", stderr);
}

static int run_cli(const WCHAR *cmd)
{
    console_init();
    WCHAR err[512] = L"";
    BOOL ok = TRUE, nowConnected = FALSE;

    if (_wcsicmp(cmd, L"/off") == 0 || _wcsicmp(cmd, L"off") == 0) {
        ok = do_disconnect(err, _countof(err));
        if (ok) wprintf(L"ELF-MN1 を切断しました。待機状態に入ります。\n");
    } else if (_wcsicmp(cmd, L"/on") == 0 || _wcsicmp(cmd, L"on") == 0) {
        ok = do_reconnect(err, _countof(err));
        if (ok) wprintf(L"ELF-MN1 を再接続しました（拡張モード）。\n");
    } else if (_wcsicmp(cmd, L"/toggle") == 0 || _wcsicmp(cmd, L"toggle") == 0) {
        ok = do_toggle(err, _countof(err), &nowConnected);
        if (ok) wprintf(nowConnected ? L"ELF-MN1 を再接続しました（拡張モード）。\n"
                                     : L"ELF-MN1 を切断しました。待機状態に入ります。\n");
    } else if (_wcsicmp(cmd, L"/status") == 0 || _wcsicmp(cmd, L"status") == 0) {
        int st = elf_status();
        wprintf(st == 1 ? L"接続中\n" : st == 0 ? L"切断中（待機状態）\n" : L"見つかりません\n");
        return st >= 0 ? 0 : 2;
    } else if (_wcsicmp(cmd, L"/list") == 0 || _wcsicmp(cmd, L"list") == 0) {
        DisplayConfig c;
        if (query_config(QDC_ALL_PATHS, &c) != ERROR_SUCCESS) {
            wprintf(L"ディスプレイ構成を取得できませんでした。\n");
            return 2;
        }
        for (UINT32 i = 0; i < c.numPaths; i++) {
            if (!c.paths[i].targetInfo.targetAvailable) continue;
            WCHAR name[64], devPath[128];
            target_name(&c.paths[i], name, _countof(name), devPath, _countof(devPath));
            wprintf(L"%-32s [%s]%s\n  %s\n",
                    name[0] ? name : L"(名前なし)",
                    (c.paths[i].flags & DISPLAYCONFIG_PATH_ACTIVE) ? L"有効" : L"無効",
                    is_elf_path(&c.paths[i]) ? L"  <- ELF-MN1" : L"",
                    devPath);
        }
        free_config(&c);
        return 0;
    } else {
        wprintf(L"使い方: ElfMn1Toggle.exe [/toggle|/off|/on|/status|/list] [/name:表示名]\n"
                L"引数なしでトレイ常駐（ダブルクリックで切断/再接続）\n");
        return 1;
    }

    if (!ok) {
        fwprintf(stderr, L"エラー: %s\n", err);
        return 2;
    }
    return 0;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmdLine, int showCmd)
{
    (void)hInst; (void)hPrev; (void)cmdLine; (void)showCmd;
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    const WCHAR *cmd = NULL;
    for (int i = 1; i < argc; i++) {
        if (_wcsnicmp(argv[i], L"/name:", 6) == 0) {
            wcsncpy_s(g_nameOverride, _countof(g_nameOverride), argv[i] + 6, _TRUNCATE);
        } else if (!cmd) {
            cmd = argv[i];
        }
    }
    int rc = cmd ? run_cli(cmd) : run_tray();
    if (argv) LocalFree(argv);
    return rc;
}
