int main() {
    print(gui_poll());
    print(gui_clear(0));
    print(gui_rect(0, 0, 10, 10, 0xFFFFFF));
    print(gui_text(0, 0, "x", 0));
    print(gui_flush());
    print(gui_close());
    print(gui_alert("title", "message"));
    return 0;
}
