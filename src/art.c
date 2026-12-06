#include "art.h"

#include <stdlib.h>
#include <string.h>

#include "../third_party/stb/stb_image.h"
#include "../third_party/stb/stb_image_write.h"

/* In stb_image_write's implementation (stb.o), not in its header. */
unsigned char* stbi_write_png_to_mem(const unsigned char* pixels, ptrdiff_t stride_bytes, int x, int y, int n, int* out_len);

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

static unsigned long long be64(const unsigned char* p)
{
	unsigned long long v = 0;
	for (int i = 0; i < 8; i++) v = v << 8 | p[i];
	return v;
}

int art_ucp_count(const unsigned char* header, size_t len)
{
	static const unsigned char MAGIC[4] = { 0xb2, 0x28, 0xc6, 0x0a };
	if (len < ART_UCP_HEADER || memcmp(header, MAGIC, 4) != 0) return -1;
	unsigned count = (unsigned)header[0x10] << 24 | (unsigned)header[0x11] << 16 | (unsigned)header[0x12] << 8 | header[0x13];
	return count > 4096 ? -1 : (int)count;
}

int art_ucp_trophies(const unsigned char* entries, size_t len)
{
	int n = 0;
	for (size_t i = 0; i + ART_UCP_ENTRY <= len; i += ART_UCP_ENTRY)
		n += memcmp(entries + i, "trop", 4) == 0 && memcmp(entries + i + 8, ".png", 5) == 0;
	return n;
}

bool art_ucp_find(const unsigned char* entries, size_t len, const char* name, unsigned long long* offset,
                  unsigned long long* size)
{
	size_t n = strlen(name);
	if (n == 0 || n >= 32) return false;
	const bool prefix = name[n - 1] == '*';
	if (prefix) n--;
	for (size_t i = 0; i + ART_UCP_ENTRY <= len; i += ART_UCP_ENTRY) {
		const unsigned char* e = entries + i;
		if (memcmp(e, name, n) != 0 || (!prefix && e[n] != 0)) continue;
		*offset = be64(e + 32);
		*size = be64(e + 40);
		return true;
	}
	return false;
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

/* Each target pixel is the average of the source pixels it covers. */
static void shrink(const unsigned char* pixels, int w, int h, unsigned char* small, int nw, int nh)
{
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
}

unsigned char* art_png(const unsigned char* data, size_t len, int max_side, int* out_len)
{
	*out_len = 0;
	if (len == 0 || len > 64u * 1024 * 1024) return NULL;
	int w, h, channels;
	unsigned char* pixels = stbi_load_from_memory(data, (int)len, &w, &h, &channels, 3);
	if (!pixels) return NULL;
	int longer = w > h ? w : h, nw = w, nh = h;
	if (longer > max_side) {
		nw = (int)((long long)w * max_side / longer);
		nh = (int)((long long)h * max_side / longer);
		if (nw < 1) nw = 1;
		if (nh < 1) nh = 1;
	}
	unsigned char* small = malloc((size_t)nw * (size_t)nh * 3);
	unsigned char* png = NULL;
	if (small) {
		shrink(pixels, w, h, small, nw, nh);
		png = stbi_write_png_to_mem(small, nw * 3, nw, nh, 3, out_len);
		free(small);
	}
	stbi_image_free(pixels);
	return png;
}

size_t art_jpeg(const unsigned char* png, size_t len, unsigned char* out, size_t cap)
{
	return art_jpeg_width(png, len, ART_WIDTH, out, cap);
}

size_t art_jpeg_width(const unsigned char* png, size_t len, int width, unsigned char* out, size_t cap)
{
	if (len == 0 || len > 64u * 1024 * 1024) return 0;
	int w, h, channels;
	unsigned char* pixels = stbi_load_from_memory(png, (int)len, &w, &h, &channels, 3);
	if (!pixels) return 0;
	int nw = w > width ? width : w;
	int nh = (int)((long long)h * nw / w);
	if (nh < 1) nh = 1;
	unsigned char* small = malloc((size_t)nw * (size_t)nh * 3);
	if (!small) {
		stbi_image_free(pixels);
		return 0;
	}
	shrink(pixels, w, h, small, nw, nh);
	stbi_image_free(pixels);
	size_t size = encode(small, nw, nh, out, cap);
	free(small);
	return size;
}
