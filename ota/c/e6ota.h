/* e6ota: the signed update manifest (format in ota/README.md), sha512, ed25519.
 * plain c without libc, it builds into the symbian exe too */
#ifndef E6OTA_H
#define E6OTA_H

#ifdef __cplusplus
extern "C" {
#endif

#define E6OTA_MAX_FILES 4
#define E6OTA_MAX_MANIFEST 4096

enum{
	E6OTA_OK = 0,
	E6OTA_FORMAT = -1,
	E6OTA_SIGNATURE = -2,
	E6OTA_NAME = -3,
	E6OTA_HASH = -4,
};

struct e6ota_file{
	char name[16];
	unsigned long long size;
	unsigned char sha512[64];
	char path[96];
};

struct e6ota_manifest{
	int format;
	unsigned long long serial;
	char version[64];
	char source[160];
	unsigned long long cfw;
	char cfw_url[160];
	int nfiles;
	struct e6ota_file file[E6OTA_MAX_FILES];
};

struct e6ota_sha512{
	unsigned char h[64];
	unsigned char buf[128];
	unsigned long long len;
	unsigned int fill;
};

extern const unsigned char e6ota_pubkey[32];

int e6ota_manifest_open(const char *aText, int aLen, const unsigned char aKey[32],
	struct e6ota_manifest *aOut);

void e6ota_sha512_init(struct e6ota_sha512 *c);
void e6ota_sha512_update(struct e6ota_sha512 *c, const unsigned char *d, unsigned long n);
void e6ota_sha512_final(struct e6ota_sha512 *c, unsigned char out[64]);

/* format 2 only: e6bfix exe + ldd, go to C:\sys\bin (both or neither) */
int e6ota_file_boot(const struct e6ota_file *aFile);

int e6ota_file_check(const struct e6ota_file *aFile, unsigned long long aSize,
	const unsigned char aSha512[64]);

const char *e6ota_error(int aErr);

#ifdef __cplusplus
}
#endif
#endif
