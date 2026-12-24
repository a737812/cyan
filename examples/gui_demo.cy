// Minimal GUI demo: a window with a red box and a text label.
// Needs a display (X11 on Linux/BSD); without one gui_open returns 0 and the
// program just prints a notice.
int main() {
    if (gui_open("Cyan GUI demo", 400, 300) == 0) {
        print("no display available");
        return 0;
    }
    for (int frame = 0; frame < 600; frame++) {
        gui_clear(0x1e1e2e);
        gui_rect(40, 40, 120, 60, 0xe06c75);
        gui_rect(200, 40, 120, 60, 0x98c379);
        gui_text(40, 140, "Hello from Cyan!", 0xffffff);
        gui_text(40, 170, "close the window to exit", 0xabb2bf);
        gui_flush();
        if (gui_poll() == 1) break;
        sleep_ms(16);
    }
    gui_close();
    return 0;
}
