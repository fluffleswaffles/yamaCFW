/* streamed sha512 against python's: random lengths, random chunking */
#include <stdio.h>
#include <stdlib.h>
#include "e6ota.h"
const unsigned char e6ota_pubkey[32];
int main(int argc, char **argv){
	static unsigned char buf[4096];
	int len = atoi(argv[1]), seed = atoi(argv[2]), i = 0;
	struct e6ota_sha512 c;
	unsigned char out[64];
	srand(seed);
	for(int k = 0; k < len; k++){buf[k] = (unsigned char)(k * 131 + seed);}
	e6ota_sha512_init(&c);
	while(i < len){
		int n = rand() % 300;
		if(n > len - i){n = len - i;}
		e6ota_sha512_update(&c, buf + i, n);
		i += n;
	}
	e6ota_sha512_final(&c, out);
	for(int k = 0; k < 64; k++){printf("%02x", out[k]);}
	printf("\n");
	return 0;
}
