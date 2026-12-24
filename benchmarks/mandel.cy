/* Mandelbrot escape-time, 512x384, max_iter 256, pure double math (no output buffer) */
int main() {
    int W = 512;
    int H = 384;
    int max_iter = 256;
    double xmin = -2.1;
    double xmax = 0.7;
    double ymin = -1.05;
    double ymax = 1.05;
    int checksum = 0;
    int black = 0;
    for (int py = 0; py < H; py++) {
        double ci = ymin + (ymax - ymin) * (to_double(py) / to_double(H - 1));
        for (int px = 0; px < W; px++) {
            double cr = xmin + (xmax - xmin) * (to_double(px) / to_double(W - 1));
            double zr = 0.0;
            double zi = 0.0;
            int i = 0;
            while (i < max_iter) {
                double zr2 = zr * zr;
                double zi2 = zi * zi;
                if (zr2 + zi2 > 4.0) break;
                zi = 2.0 * zr * zi + ci;
                zr = zr2 - zi2 + cr;
                i++;
            }
            int r = (i * 5) % 256;
            int g = (i * 3 + 85) % 256;
            int b = (i * 7 + 170) % 256;
            if (i == max_iter) { r = 0; g = 0; b = 0; black++; }
            checksum = (checksum + r * 3 + g * 5 + b * 7) % 1000003;
        }
    }
    print(checksum);
    print(black);
    return 0;
}
