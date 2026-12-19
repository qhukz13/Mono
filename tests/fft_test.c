/* checks the real-input FFT used by music.c against a direct DFT */
#include <complex.h>
#include <math.h>
#include <stdio.h>
#define NFFT 4096
#define NH (NFFT / 2)
static float complex twiddle[NH / 2], split_w[NH];
static void fft_init(void) {
  for (int i = 0; i < NH / 2; i++) twiddle[i] = cosf(-2 * (float)M_PI * i / NH) + I * sinf(-2 * (float)M_PI * i / NH);
  for (int k = 0; k < NH; k++) split_w[k] = cosf(-2 * (float)M_PI * k / NFFT) + I * sinf(-2 * (float)M_PI * k / NFFT);
}
static void fft(float complex *a, int n) {
  for (int i = 1, j = 0; i < n; i++) { int bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit;
    if (i < j) { float complex t = a[i]; a[i] = a[j]; a[j] = t; } }
  for (int len = 2; len <= n; len <<= 1) { int step = n / len;
    for (int i = 0; i < n; i += len) for (int j = 0; j < len / 2; j++) {
      float complex u = a[i + j], v = a[i + j + len / 2] * twiddle[j * step]; a[i + j] = u + v; a[i + j + len / 2] = u - v; } }
}
int main(void) {
  static float x[NFFT]; static float complex buf[NH], spec[NH];
  for (int i = 0; i < NFFT; i++) x[i] = 0.7f * sinf(2 * M_PI * 37 * i / NFFT) + 0.2f * cosf(2 * M_PI * 900 * i / NFFT) + 0.05f * ((i * 7919) % 13 - 6);
  fft_init();
  for (int i = 0; i < NH; i++) buf[i] = x[2 * i] + I * x[2 * i + 1];
  fft(buf, NH);
  for (int k = 0; k < NH; k++) { float complex zk = buf[k], zc = conjf(buf[(NH - k) & (NH - 1)]);
    spec[k] = 0.5f * (zk + zc) - 0.5f * I * split_w[k] * (zk - zc); }
  double maxerr = 0, maxmag = 0;
  for (int k = 0; k < NH; k += 7) { double complex d = 0;
    for (int n = 0; n < NFFT; n++) d += x[n] * cexp(-2 * I * M_PI * (double)k * n / NFFT);
    double e = cabs(d - spec[k]); if (e > maxerr) maxerr = e; if (cabs(d) > maxmag) maxmag = cabs(d); }
  printf("max abs error %.4f (peak magnitude %.1f) -> %s\n", maxerr, maxmag, maxerr < 1e-3 * maxmag ? "PASS" : "FAIL");
  return maxerr < 1e-3 * maxmag ? 0 : 1;
}
