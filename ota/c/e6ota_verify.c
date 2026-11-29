/* e6ota-verify MANIFEST [DIR]: the signature, and with DIR the files in it.
 * prints the manifest, exit 0 ok, 1 doesn't verify, 2 usage/io */
#include <stdio.h>
#include <string.h>
#include "e6ota.h"

static int check(const struct e6ota_file *f, const char *dir){
	static unsigned char buf[1 << 16];
	char path[512];
	struct e6ota_sha512 c;
	unsigned char sha[64];
	unsigned long long size = 0;
	size_t n;
	FILE *in;
	snprintf(path, sizeof(path), "%s/%s", dir, f->name);
	in = fopen(path, "rb");
	if(!in){fprintf(stderr, "e6ota-verify: can't open %s\n", path); return 2;}
	e6ota_sha512_init(&c);
	while((n = fread(buf, 1, sizeof(buf), in)) > 0){
		e6ota_sha512_update(&c, buf, n);
		size += n;
	}
	fclose(in);
	e6ota_sha512_final(&c, sha);
	if(e6ota_file_check(f, size, sha) != E6OTA_OK){
		fprintf(stderr, "e6ota-verify: %s: %s\n", path, e6ota_error(E6OTA_HASH));
		return 1;
	}
	return 0;
}

int main(int argc, char **argv){
	static char text[E6OTA_MAX_MANIFEST + 1];
	struct e6ota_manifest m;
	FILE *in;
	int len, r, i;
	if(argc < 2 || argc > 3){
		fprintf(stderr, "usage: e6ota-verify MANIFEST [DIR]\n");
		return 2;
	}
	in = fopen(argv[1], "rb");
	if(!in){fprintf(stderr, "e6ota-verify: can't open %s\n", argv[1]); return 2;}
	len = (int)fread(text, 1, sizeof(text), in);
	fclose(in);
	r = e6ota_manifest_open(text, len, e6ota_pubkey, &m);
	if(r != E6OTA_OK){
		fprintf(stderr, "e6ota-verify: %s: %s\n", argv[1], e6ota_error(r));
		return 1;
	}
	printf("format %d\nserial %llu\nversion %s\n", m.format, m.serial, m.version);
	if(m.source[0]){printf("source %s\n", m.source);}
	if(m.cfw){printf("cfw %llu %s\n", m.cfw, m.cfw_url);}
	for(i = 0; i < m.nfiles; i++){
		printf("file %s %llu %s\n", m.file[i].name, m.file[i].size, m.file[i].path);
	}
	if(argc == 3){
		for(i = 0; i < m.nfiles; i++){
			r = check(&m.file[i], argv[2]);
			if(r){return r;}
		}
	}
	return 0;
}
