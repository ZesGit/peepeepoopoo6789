/* build: x86_64-w64-mingw32-gcc -O2 -o viewer.exe viewer.c -lws2_32 -lgdi32 -luser32 */
#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

static SOCKET g_s; static HWND g_w, g_out, g_in; static WNDPROC g_old;
static int g_vx, g_vy, g_vw = 1920, g_vh = 1080;
static HBITMAP g_bm; static HDC g_mem; static void *g_bits; static int g_bw, g_bh;
static char g_b[65536]; static int g_n, g_i;
static volatile int g_live = 1, g_sh = 0, g_mode = 0, g_consH = 0;

static void sa(const void *p, int n)
{ const char *q = p; int k; while (n > 0) { k = send(g_s, q, n, 0); if (k <= 0) return; q += k; n -= k; } }
static void sl(const char *p) { sa(p, (int)strlen(p)); sa("\n", 1); }

static int cl(char *o, int cap)
{
    int n = 0;
    for (;;) {
        if (g_i >= g_n) { g_n = recv(g_s, g_b, sizeof(g_b), 0); g_i = 0; if (g_n <= 0) return 0; }
        char ch = g_b[g_i++];
        if (ch == '\n') { o[n] = 0; return 1; }
        if (n < cap - 1) o[n++] = ch;
    }
}
static int cr(char *o, int len)
{
    while (len > 0) {
        if (g_i >= g_n) { g_n = recv(g_s, g_b, sizeof(g_b), 0); g_i = 0; if (g_n <= 0) return 0; }
        int k = g_n - g_i; if (k > len) k = len;
        memcpy(o, g_b + g_i, k); g_i += k; o += k; len -= k;
    }
    return 1;
}

static void frame(char *d, int len)
{
    int w, h, c;
    unsigned char *px = stbi_load_from_memory((unsigned char*)d, len, &w, &h, &c, 3);
    if (!px) return;
    if (!g_bm || w != g_bw || h != g_bh) {
        if (g_mem) { DeleteDC(g_mem); g_mem = NULL; }
        if (g_bm) { DeleteObject(g_bm); g_bm = NULL; }
        BITMAPINFO bi; ZeroMemory(&bi, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        HDC sdc = GetDC(NULL);
        g_bm = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &g_bits, NULL, 0);
        ReleaseDC(NULL, sdc);
        g_mem = CreateCompatibleDC(NULL);
        SelectObject(g_mem, g_bm);
        g_bw = w; g_bh = h;
    }
    unsigned char *o = g_bits;
    for (int i = 0; i < w * h; i++) {
        o[i*4] = px[i*3+2]; o[i*4+1] = px[i*3+1]; o[i*4+2] = px[i*3]; o[i*4+3] = 255;
    }
    free(px);
    InvalidateRect(g_w, NULL, FALSE);
}

static void out(const char *s)
{
    int n = GetWindowTextLengthA(g_out);
    SendMessageA(g_out, EM_SETSEL, n, n);
    SendMessageA(g_out, EM_REPLACESEL, FALSE, (LPARAM)s);
    SendMessageA(g_out, EM_SCROLLCARET, 0, 0);
}

static void toggle(void)
{
    RECT r; GetClientRect(g_w, &r);
    if (g_consH) {
        g_consH = 0;
        ShowWindow(g_out, SW_HIDE); ShowWindow(g_in, SW_HIDE);
        SetFocus(g_w);
    } else {
        g_consH = 180;
        MoveWindow(g_out, 0, r.bottom - 180, r.right, 154, TRUE);
        MoveWindow(g_in, 0, r.bottom - 26, r.right, 26, TRUE);
        ShowWindow(g_out, SW_SHOW); ShowWindow(g_in, SW_SHOW);
        SetFocus(g_in);
    }
    InvalidateRect(g_w, NULL, TRUE);
}

static DWORD WINAPI rx(LPVOID p)
{
    char line[4096], *buf = malloc(1 << 22);
    while (1) {
        if (g_sh) {
            int n = recv(g_s, g_b, sizeof(g_b), 0);
            if (n <= 0) break;
            char tmp[65537]; memcpy(tmp, g_b, n); tmp[n] = 0;
            char *f = strstr(tmp, "[fin]");
            if (f) { *f = 0; g_sh = 0; SetTimer(g_w, 1, 180, NULL); }
            out(tmp);
        } else {
            if (!cl(line, sizeof(line))) break;
            if (!strncmp(line, "GEO ", 4)) sscanf(line + 4, "%d %d %d %d", &g_vx, &g_vy, &g_vw, &g_vh);
            else if (!strncmp(line, "IMG ", 4)) {
                int n = atoi(line + 4);
                if (n > 0 && n < (1 << 22) && cr(buf, n)) frame(buf, n);
            }
        }
    }
    g_live = 0;
    PostMessage(g_w, WM_CLOSE, 0, 0);
    return 0;
}

static void map(LPARAM l, int *x, int *y)
{
    RECT r; GetClientRect(g_w, &r);
    int hh = r.bottom - g_consH; if (hh < 1) hh = 1;
    *x = g_vx + (int)((short)LOWORD(l)) * g_vw / (r.right ? r.right : 1);
    *y = g_vy + (int)((short)HIWORD(l)) * g_vh / hh;
}

static LRESULT CALLBACK inp(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_KEYDOWN && w == VK_RETURN) {
        char line[2048], e[2200];
        GetWindowTextA(h, line, sizeof(line));
        SetWindowTextA(h, "");
        if (!g_sh) { g_sh = 1; KillTimer(g_w, 1); sl("sh"); }
        sa(line, (int)strlen(line)); sa("\r\n", 2);
        wsprintfA(e, "\r\n> %s\r\n", line);
        out(e);
        return 0;
    }
    if (m == WM_KEYDOWN && w == VK_F2) { toggle(); return 0; }
    return CallWindowProc(g_old, h, m, w, l);
}

static LRESULT CALLBACK wp(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char b[64]; int x, y;
    switch (m) {
    case WM_MOUSEMOVE: map(l, &x, &y); wsprintfA(b, "mm %d %d", x, y); sl(b); break;
    case WM_LBUTTONDOWN: case WM_LBUTTONUP:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_MBUTTONDOWN: case WM_MBUTTONUP: {
        int btn = (m == WM_RBUTTONDOWN || m == WM_RBUTTONUP) ? 1
                : (m == WM_MBUTTONDOWN || m == WM_MBUTTONUP) ? 2 : 0;
        int dn = (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN);
        wsprintfA(b, "%s %d", dn ? "md" : "mu", btn); sl(b); break; }
    case WM_MOUSEWHEEL:
        wsprintfA(b, "kd %d", GET_WHEEL_DELTA_WPARAM(w) > 0 ? 0x26 : 0x28); sl(b);
        wsprintfA(b, "ku %d", GET_WHEEL_DELTA_WPARAM(w) > 0 ? 0x26 : 0x28); sl(b); break;
    case WM_KEYDOWN:
        if (w == VK_F2) { toggle(); break; }
        if (!g_consH && w >= '0' && w <= '4') { g_mode = (int)(w - '0'); break; }
        wsprintfA(b, "kd %d", (int)w); sl(b); break;
    case WM_SYSKEYDOWN: wsprintfA(b, "kd %d", (int)w); sl(b); break;
    case WM_KEYUP:   case WM_SYSKEYUP: wsprintfA(b, "ku %d", (int)w); sl(b); break;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT r; GetClientRect(h, &r);
        int hh = r.bottom - g_consH; if (hh < 1) hh = 1;
        if (g_mem) { SetStretchBltMode(dc, HALFTONE);
                     StretchBlt(dc, 0, 0, r.right, hh, g_mem, 0, 0, g_bw, g_bh, SRCCOPY); }
        EndPaint(h, &ps); break; }
    case WM_TIMER: if (g_live && !g_sh) { if (g_mode) wsprintfA(b, "shot %d", g_mode - 1); else lstrcpyA(b, "shot all"); sl(b); } break;
    case WM_DESTROY: PostQuitMessage(0); break;
    }
    return DefWindowProc(h, m, w, l);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR c, int n)
{
    WSADATA wd; WSAStartup(0x202, &wd);
    SOCKADDR_IN a; ZeroMemory(&a, sizeof(a));
    a.sin_family = AF_INET; a.sin_port = htons(4444);
    a.sin_addr.s_addr = inet_addr("127.0.0.1");
    g_s = socket(AF_INET, SOCK_STREAM, 0);
    if (connect(g_s, (SOCKADDR*)&a, sizeof(a)) != 0) {
        MessageBoxA(0, "connect failed", "viewer", 0); return 1;
    }
    WNDCLASSA wc; ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = wp; wc.hInstance = hi;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = "v";
    RegisterClassA(&wc);
    g_w = CreateWindowA("v", "remote", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                        0, 0, 1280, 720, NULL, NULL, hi, NULL);
    g_out = CreateWindowA("EDIT", "", WS_CHILD | WS_BORDER | ES_MULTILINE | ES_READONLY
                          | WS_VSCROLL | ES_AUTOVSCROLL, 0, 0, 0, 0, g_w, NULL, hi, NULL);
    g_in = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
                           WS_CHILD | ES_AUTOHSCROLL, 0, 0, 0, 0, g_w, NULL, hi, NULL);
    g_old = (WNDPROC)SetWindowLongPtrA(g_in, GWLP_WNDPROC, (LONG_PTR)inp);

    CreateThread(NULL, 0, rx, NULL, 0, NULL);
    SetTimer(g_w, 1, 180, NULL);

    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessage(&msg); }
    return 0;
}