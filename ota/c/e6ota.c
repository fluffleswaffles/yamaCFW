/* e6ota: manifest signature + parsing, streamed sha512 (e6ota.h) */
#include "e6ota.h"
#include "tweetnacl.h"

typedef unsigned char u8;
typedef unsigned long long u64;

/* tweetnacl wants it for signing, which a client never does */
void randombytes(u8 *x, u64 n){
	u64 i;
	for(i = 0; i < n; i++){x[i] = 0;}
}

/* format 1 knows the first two; boot files from index 2 */
static const char *const e6ota_names[] = {"Image", "e6.dtb", "e6bfix.exe", "e6bfix.ldd"};
#define E6OTA_BOOT 2

static const u8 sha512_iv[64] = {
	0x6a,0x09,0xe6,0x67,0xf3,0xbc,0xc9,0x08, 0xbb,0x67,0xae,0x85,0x84,0xca,0xa7,0x3b,
	0x3c,0x6e,0xf3,0x72,0xfe,0x94,0xf8,0x2b, 0xa5,0x4f,0xf5,0x3a,0x5f,0x1d,0x36,0xf1,
	0x51,0x0e,0x52,0x7f,0xad,0xe6,0x82,0xd1, 0x9b,0x05,0x68,0x8c,0x2b,0x3e,0x6c,0x1f,
	0x1f,0x83,0xd9,0xab,0xfb,0x41,0xbd,0x6b, 0x5b,0xe0,0xcd,0x19,0x13,0x7e,0x21,0x79};

void e6ota_sha512_init(struct e6ota_sha512 *c){
	int i;
	for(i = 0; i < 64; i++){c->h[i] = sha512_iv[i];}
	c->len = 0;
	c->fill = 0;
}

void e6ota_sha512_update(struct e6ota_sha512 *c, const u8 *d, unsigned long n){
	c->len += n;
	if(c->fill){
		while(n && c->fill < 128){c->buf[c->fill++] = *d++; n--;}
		if(c->fill < 128){return;}
		crypto_hashblocks(c->h, c->buf, 128);
		c->fill = 0;
	}
	if(n >= 128){
		unsigned long whole = n & ~127ul;
		crypto_hashblocks(c->h, d, whole);
		d += whole;
		n -= whole;
	}
	while(n){c->buf[c->fill++] = *d++; n--;}
}

void e6ota_sha512_final(struct e6ota_sha512 *c, u8 out[64]){
	u8 x[256];
	u64 bits = c->len << 3;
	unsigned int i, n = c->fill;
	for(i = 0; i < 256; i++){x[i] = 0;}
	for(i = 0; i < n; i++){x[i] = c->buf[i];}
	x[n] = 128;
	n = n < 112 ? 128 : 256;
	x[n - 9] = (u8)(c->len >> 61);
	for(i = 0; i < 8; i++){x[n - 1 - i] = (u8)(bits >> (8 * i));}
	crypto_hashblocks(c->h, x, n);
	for(i = 0; i < 64; i++){out[i] = c->h[i];}
}

static int hexval(char c){
	if(c >= '0' && c <= '9'){return c - '0';}
	if(c >= 'a' && c <= 'f'){return c - 'a' + 10;}
	return -1;
}

static int unhex(const char *s, int len, u8 *out){
	int i;
	for(i = 0; i < len; i++){
		int a = hexval(s[2 * i]), b = hexval(s[2 * i + 1]);
		if(a < 0 || b < 0){return -1;}
		out[i] = (u8)(a << 4 | b);
	}
	return 0;
}

static int same(const char *a, const char *b, int n){
	int i;
	for(i = 0; i < n; i++){if(a[i] != b[i]){return 0;}}
	return b[n] == 0;
}

static int word(const char **p, const char *end){
	const char *s = *p;
	int n = 0;
	while(s + n < end && s[n] != ' '){n++;}
	*p = s + n + (s + n < end ? 1 : 0);
	return n;
}

static int number(const char *s, int n, u64 *out){
	u64 v = 0;
	int i;
	if(n < 1 || n > 19){return -1;}
	for(i = 0; i < n; i++){
		if(s[i] < '0' || s[i] > '9'){return -1;}
		v = v * 10 + (u64)(s[i] - '0');
	}
	*out = v;
	return 0;
}

static int safe_path(const char *s, int n){
	int i;
	if(n < 1 || s[0] == '/'){return 0;}
	for(i = 0; i < n; i++){
		if(s[i] <= ' ' || s[i] > '~' || s[i] == '\\' || s[i] == ':'){return 0;}
		if(s[i] == '.' && i + 1 < n && s[i + 1] == '.'){return 0;}
	}
	return 1;
}

static int text(const char *s, int n, char *out, int max, int aWord){
	int i;
	if(n < 1 || n >= max){return -1;}
	for(i = 0; i < n; i++){
		if(s[i] < ' ' || s[i] > '~' || (aWord && s[i] == ' ')){return -1;}
		out[i] = s[i];
	}
	out[n] = 0;
	return 0;
}

static int parse(const char *t, int len, struct e6ota_manifest *m){
	const char *p = t, *end = t + len;
	int line = 0, have_serial = 0, have_version = 0, have_source = 0, have_cfw = 0, boot = 0;
	m->nfiles = 0;
	m->version[0] = 0;
	m->source[0] = 0;
	m->cfw = 0;
	m->cfw_url[0] = 0;
	while(p < end){
		const char *e = p, *q, *w;
		int n;
		while(e < end && *e != '\n'){e++;}
		if(e == end){return E6OTA_FORMAT;}
		q = p;
		w = q;
		n = word(&q, e);
		if(line == 0){
			if(!same(w, "e6ota", n) || e - q != 1 || (*q != '1' && *q != '2')){return E6OTA_FORMAT;}
			m->format = *q - '0';
		}
		else if(same(w, "serial", n)){
			if(have_serial++ || number(q, (int)(e - q), &m->serial)){return E6OTA_FORMAT;}
		}
		else if(same(w, "version", n)){
			if(have_version++ || text(q, (int)(e - q), m->version, sizeof(m->version), 0)){return E6OTA_FORMAT;}
		}
		else if(same(w, "source", n)){
			if(have_source++ || text(q, (int)(e - q), m->source, sizeof(m->source), 1)){return E6OTA_FORMAT;}
		}
		else if(same(w, "cfw", n)){
			const char *num = q;
			int ln = word(&q, e);
			if(have_cfw++ || number(num, ln, &m->cfw) || m->cfw == 0 ||
					text(q, (int)(e - q), m->cfw_url, sizeof(m->cfw_url), 1)){return E6OTA_FORMAT;}
		}
		else if(same(w, "file", n)){
			struct e6ota_file *f;
			const char *name, *size, *hash, *path;
			int ln, ls, lh, lp, i, known = 0;
			if(m->nfiles == E6OTA_MAX_FILES){return E6OTA_FORMAT;}
			f = &m->file[m->nfiles];
			name = q; ln = word(&q, e);
			size = q; ls = word(&q, e);
			hash = q; lh = word(&q, e);
			path = q; lp = word(&q, e);
			if(q != e || lh != 128 || lp >= (int)sizeof(f->path) || !safe_path(path, lp)){return E6OTA_FORMAT;}
			if(number(size, ls, &f->size) || unhex(hash, 64, f->sha512)){return E6OTA_FORMAT;}
			for(i = 0; i < (m->format == 1 ? E6OTA_BOOT : (int)(sizeof(e6ota_names) / sizeof(e6ota_names[0]))); i++){
				if(same(name, e6ota_names[i], ln)){known = 1; boot += i >= E6OTA_BOOT;}
			}
			if(!known){return E6OTA_NAME;}
			for(i = 0; i < m->nfiles; i++){
				if(same(name, m->file[i].name, ln)){return E6OTA_NAME;}
			}
			for(i = 0; i < ln; i++){f->name[i] = name[i];}
			f->name[ln] = 0;
			for(i = 0; i < lp; i++){f->path[i] = path[i];}
			f->path[lp] = 0;
			m->nfiles++;
		}
		else{return E6OTA_FORMAT;}
		line++;
		p = e + 1;
	}
	if(boot == 1){return E6OTA_NAME;}
	return have_serial && have_version && m->nfiles ? E6OTA_OK : E6OTA_FORMAT;
}

int e6ota_manifest_open(const char *t, int len, const u8 key[32], struct e6ota_manifest *m){
	static u8 sm[64 + E6OTA_MAX_MANIFEST], msg[64 + E6OTA_MAX_MANIFEST];
	u64 mlen;
	int body = len - (4 + 128 + 1), i;
	if(len > E6OTA_MAX_MANIFEST || body < 1){return E6OTA_FORMAT;}
	if(t[body - 1] != '\n' || !same(t + body, "sig ", 4) || t[len - 1] != '\n'){return E6OTA_FORMAT;}
	if(unhex(t + body + 4, 64, sm)){return E6OTA_FORMAT;}
	for(i = 0; i < body; i++){sm[64 + i] = (u8)t[i];}
	if(crypto_sign_open(msg, &mlen, sm, (u64)(64 + body), key) != 0){return E6OTA_SIGNATURE;}
	return parse(t, body, m);
}

int e6ota_file_boot(const struct e6ota_file *f){
	int i, n;
	for(i = E6OTA_BOOT; i < (int)(sizeof(e6ota_names) / sizeof(e6ota_names[0])); i++){
		for(n = 0; e6ota_names[i][n] && e6ota_names[i][n] == f->name[n]; n++){}
		if(!e6ota_names[i][n] && !f->name[n]){return 1;}
	}
	return 0;
}

int e6ota_file_check(const struct e6ota_file *f, unsigned long long size, const u8 sha[64]){
	int i, d = 0;
	if(size != f->size){return E6OTA_HASH;}
	for(i = 0; i < 64; i++){d |= sha[i] ^ f->sha512[i];}
	return d ? E6OTA_HASH : E6OTA_OK;
}

const char *e6ota_error(int e){
	switch(e){
	case E6OTA_OK: return "ok";
	case E6OTA_FORMAT: return "not a valid update manifest";
	case E6OTA_SIGNATURE: return "bad signature";
	case E6OTA_NAME: return "unexpected file in the manifest";
	case E6OTA_HASH: return "file doesn't match the manifest";
	}
	return "unknown error";
}
