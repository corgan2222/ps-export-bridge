#include "art.h"

#include <stdlib.h>
#include <string.h>

#include "../third_party/stb/stb_image.h"
#include "../third_party/stb/stb_image_write.h"

typedef struct {
	unsigned char* out;
	size_t cap, used;
	int overflow;
} sink;

static void write_to(void* context, void* data, int size)
{
	sink* s = context;
	if (s->overflow || size < 0 || s->used + (size_t)size > s->cap) {
		s->overflow = 1;
		return;
	}
	memcpy(s->out + s->used, data, (size_t)size);
	s->used += (size_t)size;
}

static size_t encode(const unsigned char* rgb, int w, int h, unsigned char* out, size_t cap)
{
	static const int QUALITIES[] = { 75, 60, 45, 30 };
	for (size_t i = 0; i < sizeof(QUALITIES) / sizeof(QUALITIES[0]); i++) {
		sink s = { out, cap, 0, 0 };
		if (stbi_write_jpg_to_func(write_to, &s, w, h, 3, rgb, QUALITIES[i]) && !s.overflow) return s.used;
	}
	return 0;
}

size_t art_placeholder(unsigned char* out, size_t cap)
{
	enum { H = 270 };
	unsigned char* rgb = malloc((size_t)ART_WIDTH * H * 3);
	if (!rgb) return 0;
	for (size_t i = 0; i < (size_t)ART_WIDTH * H; i++) {
		rgb[i * 3] = 0x06;
		rgb[i * 3 + 1] = 0x09;
		rgb[i * 3 + 2] = 0x14;
	}
	size_t size = encode(rgb, ART_WIDTH, H, out, cap);
	free(rgb);
	return size;
}

size_t art_jpeg(const unsigned char* png, size_t len, unsigned char* out, size_t cap)
{
	if (len == 0 || len > 64u * 1024 * 1024) return 0;
	int w, h, channels;
	unsigned char* pixels = stbi_load_from_memory(png, (int)len, &w, &h, &channels, 3);
	if (!pixels) return 0;
	int nw = w > ART_WIDTH ? ART_WIDTH : w;
	int nh = (int)((long long)h * nw / w);
	if (nh < 1) nh = 1;
	unsigned char* small = malloc((size_t)nw * (size_t)nh * 3);
	if (!small) {
		stbi_image_free(pixels);
		return 0;
	}
	/* Each target pixel is the average of the source pixels it covers. */
	for (int y = 0; y < nh; y++) {
		int y0 = (int)((long long)y * h / nh), y1 = (int)((long long)(y + 1) * h / nh);
		if (y1 <= y0) y1 = y0 + 1;
		for (int x = 0; x < nw; x++) {
			int x0 = (int)((long long)x * w / nw), x1 = (int)((long long)(x + 1) * w / nw);
			if (x1 <= x0) x1 = x0 + 1;
			unsigned sum[3] = { 0, 0, 0 }, n = 0;
			for (int sy = y0; sy < y1; sy++)
				for (int sx = x0; sx < x1; sx++, n++)
					for (int c = 0; c < 3; c++) sum[c] += pixels[((size_t)sy * (size_t)w + (size_t)sx) * 3 + (size_t)c];
			for (int c = 0; c < 3; c++) small[((size_t)y * (size_t)nw + (size_t)x) * 3 + (size_t)c] = (unsigned char)(sum[c] / n);
		}
	}
	stbi_image_free(pixels);
	size_t size = encode(small, nw, nh, out, cap);
	free(small);
	return size;
}
