// Cyan GUI demo: immediate-mode window with shapes, text, input, clipboard and widgets.
// Needs a display (X11 on Linux/BSD); without one gui_open returns 0 and the
// program just prints a notice.
int main() {
    if (gui_open("Cyan GUI demo", 640, 420) == 0) {
        print("no display available");
        return 0;
    }
    string name = "";
    int flags = 1;
    int volume = 40;
    int clicks = 0;
    for (int frame = 0; frame < 100000; frame++) {
        gui_clear(0x1e1e2e);
        // shapes
        gui_rect(24, 24, 120, 60, 0xe06c75);
        gui_rect_line(24, 24, 120, 60, 0xffffff);
        gui_line(170, 54, 320, 54, 0x98c379);
        gui_circle(390, 54, 34, 0x61afef);
        gui_circle_line(390, 54, 34, 0xffffff);
        gui_ellipse(520, 54, 56, 26, 0xc678dd);
        gui_ellipse_line(520, 54, 56, 26, 0xffffff);
        gui_triangle(24, 110, 120, 110, 72, 180, 0xe5c07b);
        gui_pixel(140, 145, 0xffffff);
        // text
        gui_text(170, 110, "Hello from Cyan!", 0xffffff);
        gui_text_ex(170, 140, "scaled text", 0x61afef, 2);
        int w = gui_text_width("Hello from Cyan!", 1);
        gui_line(170, 168, 170 + w, 168, 0x61afef);
        // widgets
        if (gui_button(24, 220, 140, 32, "Click me") == 1) clicks++;
        flags = gui_checkbox(190, 228, "Enable option", flags);
        volume = gui_slider(360, 228, 220, volume, 100);
        name = gui_input(24, 280, 280, 30, name);
        gui_text(24, 330, format("clicks=%d flags=%d volume=%d", clicks, flags, volume), 0xabb2bf);
        gui_text(24, 352, name, 0xffffff);
        if (gui_clipboard_set(name) == 1) {
            string back = gui_clipboard_get();
            if (str_len(back) > 0) gui_text(24, 376, back, 0x98c379);
        }
        if (gui_key_pressed(27)) break; // Esc exits
        gui_flush();
        if (gui_poll() == 1) break; // window closed
        sleep_ms(16);
    }
    gui_close();
    return 0;
}
