/* kit_rdsend.c - sends a RecompDroid game pack (.rdpack) to the phone over the local network (see kit_rdsend.h).
   Protocol (RecompDroid PackReceiver.kt):
   1. UDP broadcast "RDPACK?\n" to port 47820 (every local IPv4 network, taken as /24, and 255.255.255.255);
      the phone answers "RDPACK! <tcp port> <name>\n" (spaces of the name as '_').
   2. TCP: "RDPACK1 <size> <pc name>\t<pack name>\n" -> "ASK\n", then "GO\n" or "NO\n" once the user answered.
   3. the <size> bytes of the pack, unpacked by the phone as they arrive -> "DONE <game name>\n" or "ERR <message>\n".
   Messages are UTF-8 and built with snprintf only, so the file works with either mingw printf flavour. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <string.h>
#include "kit_rdsend.h"

#define KRS_PORT 47820
static volatile SOCKET g_sock = INVALID_SOCKET;
static volatile LONG g_abort;

void krs_abort(void) {
    InterlockedExchange(&g_abort, 1);
    SOCKET s = g_sock; if (s != INVALID_SOCKET) shutdown(s, SD_BOTH);    /* unblocks recv / send */
}
static int s_line(SOCKET s, char *b, int n) {                         /* one line without its end; -1 on error */
    int o = 0; for (;;) { char c; if (recv(s, &c, 1, 0) != 1) return -1; if (c == '\n') break; if (c != '\r' && o < n - 1) b[o++] = c; }
    b[o] = 0; return o;
}
static int fail(char *msg, int mn, const char *why) { snprintf(msg, mn, "%s", why); return g_abort ? KRS_ABORTED : KRS_FAIL; }

static int find_phone(struct sockaddr_in *ph, char *phone, int pn) {
    SOCKET u = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); if (u == INVALID_SOCKET) return 0;
    BOOL on = TRUE; setsockopt(u, SOL_SOCKET, SO_BROADCAST, (char *)&on, sizeof on);
    DWORD to = 400; setsockopt(u, SOL_SOCKET, SO_RCVTIMEO, (char *)&to, sizeof to);
    struct sockaddr_in tg[17]; int nt = 0; memset(tg, 0, sizeof tg);
    tg[nt].sin_family = AF_INET; tg[nt].sin_addr.s_addr = INADDR_BROADCAST; nt++;
    { char hn[256]; struct addrinfo hi, *ai = NULL; memset(&hi, 0, sizeof hi); hi.ai_family = AF_INET;
      if (!gethostname(hn, sizeof hn) && !getaddrinfo(hn, NULL, &hi, &ai)) {
          for (struct addrinfo *a = ai; a && nt < 17; a = a->ai_next) {
              struct sockaddr_in b = *(struct sockaddr_in *)a->ai_addr; b.sin_addr.s_addr |= htonl(0xFF); tg[nt++] = b; }
          freeaddrinfo(ai); } }
    int port = 0;
    for (int round = 0; round < 8 && !port && !g_abort; round++) {
        for (int i = 0; i < nt; i++) { tg[i].sin_port = htons(KRS_PORT); sendto(u, "RDPACK?\n", 8, 0, (struct sockaddr *)&tg[i], sizeof tg[i]); }
        for (;;) {
            char b[256], nm[100] = ""; int fl = sizeof *ph; int r = recvfrom(u, b, sizeof b - 1, 0, (struct sockaddr *)ph, &fl);
            if (r <= 0) break;
            b[r] = 0; if (sscanf(b, "RDPACK! %d %99s", &port, nm) >= 1 && port > 0 && port < 65536) {
                for (char *c = nm; *c; c++) if (*c == '_') *c = ' ';
                snprintf(phone, pn, "%s", nm[0] ? nm : "Android"); break; }
            port = 0;
        }
    }
    closesocket(u);
    if (port) ph->sin_port = htons((u_short)port);
    return port;
}

static int send_pack(SOCKET s, const char *pack, const char *name, krs_cb cb, void *ud, char *phone, int pn, char *msg, int mn) {
    if (cb) cb(ud, KRS_SEARCH, "", 0, 0);
    struct sockaddr_in ph; memset(&ph, 0, sizeof ph);
    if (!find_phone(&ph, phone, pn)) return g_abort ? KRS_ABORTED : KRS_NOTFOUND;
    if (connect(s, (struct sockaddr *)&ph, sizeof ph)) return fail(msg, mn, "cannot connect to the phone");
    wchar_t w[1100]; MultiByteToWideChar(CP_UTF8, 0, pack, -1, w, 1100); w[1099] = 0;
    HANDLE f = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (f == INVALID_HANDLE_VALUE) return fail(msg, mn, "cannot read the pack");
    LARGE_INTEGER sz; GetFileSizeEx(f, &sz);
    char pc[64] = "PC"; DWORD pcn = sizeof pc; GetComputerNameA(pc, &pcn);
    for (char *c = pc; *c; c++) if (*c == ' ' || *c == '\t') *c = '-';
    char num[24], *q = num + sizeof num; *--q = 0; unsigned long long v = (unsigned long long)sz.QuadPart;   /* no %llu: */
    do *--q = (char)('0' + v % 10); while (v /= 10);                                                         /* msvcrt */
    char h[400], l[300] = ""; int hl = snprintf(h, sizeof h, "RDPACK1 %s %s\t%s\n", q, pc, name);
    int rc;
    if (send(s, h, hl, 0) != hl || s_line(s, l, sizeof l) < 0 || strcmp(l, "ASK")) { rc = fail(msg, mn, l[0] ? l : "no answer from the phone"); goto out; }
    if (cb) cb(ud, KRS_ASK, phone, 0, (unsigned long long)sz.QuadPart);
    DWORD to = 180000; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char *)&to, sizeof to);
    if (s_line(s, l, sizeof l) < 0) { rc = fail(msg, mn, "no answer from the phone"); goto out; }
    if (!strcmp(l, "NO")) { rc = KRS_REFUSED; goto out; }
    if (strcmp(l, "GO")) { rc = fail(msg, mn, l); goto out; }
    {
        static char buf[1 << 20]; unsigned long long done = 0; DWORD n;
        while (ReadFile(f, buf, sizeof buf, &n, NULL) && n) {
            for (DWORD o = 0; o < n; ) { int r = send(s, buf + o, (int)(n - o), 0); if (r <= 0) { rc = fail(msg, mn, "connection lost"); goto out; } o += (DWORD)r; }
            done += n; if (cb) cb(ud, KRS_SEND, phone, done, (unsigned long long)sz.QuadPart);
        }
    }
    to = 300000; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char *)&to, sizeof to);
    if (s_line(s, l, sizeof l) < 0) { rc = fail(msg, mn, "no answer from the phone"); goto out; }
    if (!strncmp(l, "DONE ", 5)) { snprintf(msg, mn, "%s", l + 5); rc = KRS_OK; }
    else rc = fail(msg, mn, !strncmp(l, "ERR ", 4) ? l + 4 : l);
out:
    CloseHandle(f); return rc;
}

int krs_send(const char *pack, const char *name, krs_cb cb, void *ud, char *phone, int pn, char *msg, int mn) {
    WSADATA wd; int rc; phone[0] = 0; msg[0] = 0; InterlockedExchange(&g_abort, 0);
    if (WSAStartup(MAKEWORD(2, 2), &wd)) return fail(msg, mn, "WSAStartup");
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) rc = fail(msg, mn, "socket");
    else { g_sock = s; rc = send_pack(s, pack, name, cb, ud, phone, pn, msg, mn); g_sock = INVALID_SOCKET; closesocket(s); }
    WSACleanup();
    return g_abort ? KRS_ABORTED : rc;
}

/* ---- krs_send_dialog: small modal window around krs_send ---- */
enum { T_TITLE, T_SEARCH, T_ASK, T_SEND, T_DONE, T_NOTFOUND, T_REFUSED, T_FAIL, T_ABORTED, T_CANCEL, T_N };
static const char *TX[T_N][2] = {
    { "Send to the phone", "Envoyer au téléphone" },
    { "Looking for the phone...\n(on the phone: RecompDroid > Add a game > Receive from the PC)",
      "Recherche du téléphone...\n(sur le téléphone : RecompDroid > Ajouter un jeu > Recevoir depuis le PC)" },
    { "Accept the game on the phone (%s)...", "Accepte le jeu sur le téléphone (%s)..." },
    { "Sending to %s (installed as it arrives)...", "Envoi vers %s (installé au fur et à mesure)..." },
    { "Installed on %s: %s", "Installé sur %s : %s" },
    { "No phone found. On the phone: RecompDroid > Add a game > Receive from the PC, on the same network as this PC.",
      "Aucun téléphone trouvé. Sur le téléphone : RecompDroid > Ajouter un jeu > Recevoir depuis le PC, sur le même réseau que ce PC." },
    { "Refused on the phone.", "Refusé sur le téléphone." },
    { "Sending failed: %s", "Échec de l'envoi : %s" },
    { "Sending cancelled.", "Envoi annulé." },
    { "Cancel", "Annuler" },
};
static int fr(void) { return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_FRENCH; }
static const char *tx(int i) { return TX[i][fr()]; }

typedef struct { const char *pack, *name; char phone[100], msg[300]; volatile LONG stage, pct; int rc; } Job;
static void dlg_cb(void *ud, int stage, const char *phone, unsigned long long d, unsigned long long t) {
    Job *j = (Job *)ud; (void)phone; InterlockedExchange(&j->stage, stage); InterlockedExchange(&j->pct, t ? (LONG)(d * 100 / t) : 0);
}
static DWORD WINAPI dlg_worker(LPVOID p) {
    Job *j = (Job *)p; j->rc = krs_send(j->pack, j->name, dlg_cb, j, j->phone, sizeof j->phone, j->msg, sizeof j->msg); return 0;
}
static LRESULT CALLBACK dlg_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if ((m == WM_COMMAND && LOWORD(w) == IDCANCEL) || m == WM_CLOSE) { krs_abort(); return 0; }
    return DefWindowProcW(h, m, w, l);
}
static void set_text(HWND h, const char *u) { wchar_t w[600]; MultiByteToWideChar(CP_UTF8, 0, u, -1, w, 600); w[599] = 0; SetWindowTextW(h, w); }

int krs_send_dialog(HWND owner, const char *pack, const char *name, char *result, int rn) {
    static Job j; memset(&j, 0, sizeof j); j.pack = pack; j.name = name; j.stage = -1;
    HINSTANCE hi = GetModuleHandleW(NULL);
    WNDCLASSEXW wc = { sizeof wc }; wc.lpfnWndProc = dlg_proc; wc.hInstance = hi; wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW); wc.lpszClassName = L"KitRdSend"; RegisterClassExW(&wc);
    INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_PROGRESS_CLASS }; InitCommonControlsEx(&ic);
    HDC dc = GetDC(NULL); int dpi = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(NULL, dc);
#define D(x) MulDiv((x), dpi, 96)
    NONCLIENTMETRICSW nm = { sizeof nm }; SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof nm, &nm, 0);
    HFONT font = CreateFontIndirectW(&nm.lfMessageFont);
    DWORD st = WS_POPUP | WS_CAPTION | WS_SYSMENU; RECT r = { 0, 0, D(460), D(130) }; AdjustWindowRect(&r, st, FALSE);
    RECT o; if (owner && GetWindowRect(owner, &o)) {} else { o.left = o.top = 100; o.right = o.bottom = 700; }
    int ww = r.right - r.left, wh = r.bottom - r.top;
    wchar_t title[80]; MultiByteToWideChar(CP_UTF8, 0, tx(T_TITLE), -1, title, 80);
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"KitRdSend", title, st, (o.left + o.right - ww) / 2, (o.top + o.bottom - wh) / 2, ww, wh, owner, NULL, hi, NULL);
    HWND ht = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, D(14), D(12), D(432), D(44), h, NULL, hi, NULL);
    HWND hp = CreateWindowExW(0, PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE | PBS_SMOOTH, D(14), D(62), D(432), D(14), h, NULL, hi, NULL);
    wchar_t cl[40]; MultiByteToWideChar(CP_UTF8, 0, tx(T_CANCEL), -1, cl, 40);
    HWND hb = CreateWindowExW(0, L"BUTTON", cl, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, D(346), D(88), D(100), D(28), h, (HMENU)(INT_PTR)IDCANCEL, hi, NULL);
    SendMessageW(ht, WM_SETFONT, (WPARAM)font, TRUE); SendMessageW(hb, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageW(hp, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
    if (owner) EnableWindow(owner, FALSE);
    ShowWindow(h, SW_SHOW); SetFocus(hb);
    HANDLE t = CreateThread(NULL, 0, dlg_worker, &j, 0, NULL);
    LONG shown = -2;
    while (t && WaitForSingleObject(t, 0) == WAIT_TIMEOUT) {
        MsgWaitForMultipleObjects(1, &t, FALSE, 100, QS_ALLINPUT);
        MSG msg; while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { krs_abort(); PostQuitMessage((int)msg.wParam); break; }
            if (!IsDialogMessageW(h, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); } }
        LONG s = j.stage;
        if (s != shown) { char m[400]; snprintf(m, sizeof m, tx(s == KRS_ASK ? T_ASK : s == KRS_SEND ? T_SEND : T_SEARCH), j.phone); set_text(ht, m); shown = s; }
        SendMessageW(hp, PBM_SETPOS, s == KRS_SEND ? j.pct : 0, 0);
    }
    if (t) CloseHandle(t); else j.rc = KRS_FAIL;
    if (owner) EnableWindow(owner, TRUE);
    DestroyWindow(h); DeleteObject(font);
    if (owner) SetForegroundWindow(owner);
    switch (j.rc) {
    case KRS_OK:       snprintf(result, rn, tx(T_DONE), j.phone, j.msg); break;
    case KRS_NOTFOUND: snprintf(result, rn, "%s", tx(T_NOTFOUND)); break;
    case KRS_REFUSED:  snprintf(result, rn, "%s", tx(T_REFUSED)); break;
    case KRS_ABORTED:  snprintf(result, rn, "%s", tx(T_ABORTED)); break;
    default:           snprintf(result, rn, tx(T_FAIL), j.msg[0] ? j.msg : "?"); break;
    }
#undef D
    return j.rc;
}
