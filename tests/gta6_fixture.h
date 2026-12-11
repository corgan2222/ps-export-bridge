/* Rows of a real dump of GTA VI's stat table (01.002.001): the wanted keys under every owner they have.
   key, owner, type, decoded value (f32 as its bits). */
static const struct {
	uint64_t key;
	uint32_t owner;
	int type;
	uint64_t value;
} GTA6_FIXTURE[] = {
	{ 0x00000000fcf37417ull, 0x25350e5cu, GTA6_U64, 0x0ull }, /* 0 */
	{ 0x00000000fcf37417ull, 0x5b5eeffeu, GTA6_U64, 0x0ull }, /* 0 */
	{ 0x336165a166c83505ull, 0xa305bf01u, GTA6_I32, 0x0ull }, /* 0 */
	{ 0x66d7b9ddd3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x00000000fcf37417ull, 0x7267abb1u, GTA6_U64, 0x0ull }, /* 0 */
	{ 0x7fdaf325d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0xe759c3f0d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x40e00000ull }, /* 7 */
	{ 0x00000000fcf37417ull, 0xb3634b85u, GTA6_U64, 0x5bb4cull }, /* 375628 */
	{ 0x000000002494118aull, 0x5b5eeffeu, GTA6_I32, 0x19ull }, /* 25 */
	{ 0xda956babd3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x00000000d5188146ull, 0x25350e5cu, GTA6_U64, 0x31ebull }, /* 12779 */
	{ 0xf2100f6ed3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x09055145d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x00000000fcf37417ull, 0xe92206e3u, GTA6_U64, 0x96768ull }, /* 616296 */
	{ 0xe07dddc2d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x40d5555cull }, /* 6.66667 */
	{ 0x00000000fcf37417ull, 0xd4ccf765u, GTA6_U64, 0x0ull }, /* 0 */
	{ 0xa1a4b648d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x4036db62ull }, /* 2.85714 */
	{ 0x75fa4d0c7afe7032ull, 0x5b5eeffeu, GTA6_I32, 0x7ull }, /* 7 */
	{ 0xed95c41dd3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x7f85cc27d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x41e00000ull }, /* 28 */
	{ 0x57682babd3526971ull, 0x5b5eeffeu, GTA6_F32, 0x3f8e38daull }, /* 1.11111 */
	{ 0xd70bb3fcd3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x00000000fcf37417ull, 0x0dfcae47u, GTA6_U64, 0x0ull }, /* 0 */
	{ 0xff8e60abd3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x00000000fcf37417ull, 0xa305bf01u, GTA6_U64, 0x19716ull }, /* 104214 */
	{ 0xae6e9c22d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x417d70a4ull }, /* 15.84 */
	{ 0x7aee1fa5d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0xa49f352bd3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0xa224761ed3526971ull, 0x5b5eeffeu, GTA6_F32, 0x41555532ull }, /* 13.3333 */
	{ 0x3568f5fed3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x8dc8c1237afe7032ull, 0x5b5eeffeu, GTA6_I32, 0xeull }, /* 14 */
	{ 0xe92206e3d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x42960000ull }, /* 75 */
	{ 0x2b12592f7afe7032ull, 0x5b5eeffeu, GTA6_I32, 0x11ull }, /* 17 */
	{ 0x785b43aad3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x69ed6abbd3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x3c1ff692d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x41917454ull }, /* 18.1818 */
	{ 0x00000000d5188146ull, 0x5b5eeffeu, GTA6_U64, 0x31ebull }, /* 12779 */
	{ 0x45d2d4c4d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x00000000fcf37417ull, 0x99b6b6dcu, GTA6_U64, 0x0ull }, /* 0 */
	{ 0x00000000fcf37417ull, 0x7143df04u, GTA6_U64, 0x0ull }, /* 0 */
	{ 0x336165a1d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x40241a37ull }, /* 2.5641 */
	{ 0x8b41af94d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x00000000d5188146ull, 0xb3634b85u, GTA6_U64, 0x0ull }, /* 0 */
	{ 0x064b814ad3526971ull, 0x5b5eeffeu, GTA6_F32, 0x42c80000ull }, /* 100 */
	{ 0x9fd5c77fd3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x9cf7e52dd3526971ull, 0x5b5eeffeu, GTA6_F32, 0x41c60000ull }, /* 24.75 */
	{ 0x394a10ccd3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x00000000fcf37417ull, 0x898af4d3u, GTA6_U64, 0x35e2eull }, /* 220718 */
	{ 0x336165a166c83505ull, 0x5b5eeffeu, GTA6_I32, 0x1ull }, /* 1 */
	{ 0x00000000fcf37417ull, 0xa510dffcu, GTA6_U64, 0x0ull }, /* 0 */
	{ 0x3854e2d1d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x3f800000ull }, /* 1 */
	{ 0x03db1ca3d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x00000000fcf37417ull, 0x8186e29eu, GTA6_U64, 0x46079ull }, /* 286841 */
	{ 0x00000000d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x4141dfa4ull }, /* 12.1171 */
	{ 0xef2d00a2d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x00000000fcf37417ull, 0xc8a2cac4u, GTA6_U64, 0x1a8c1ull }, /* 108737 */
	{ 0x986f9d9bd3526971ull, 0x5b5eeffeu, GTA6_F32, 0x3f19999aull }, /* 0.6 */
	{ 0x830d57d1d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x0ull }, /* 0 */
	{ 0x0a1a8fe7d3526971ull, 0x5b5eeffeu, GTA6_F32, 0x3f2aaab0ull }, /* 0.666667 */
};
