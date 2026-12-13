proxy: proxy.c http.c cache.c http.h cache.h statuscode.h Makefile
	$(CC) -pthread -o $@ proxy.c http.c cache.c
