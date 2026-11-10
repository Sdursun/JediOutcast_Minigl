/*
 * libnix stdio with a bigger buffer: does reading, seeking back from the
 * current position (as the savegame reader does) and writing still give the
 * right bytes, and how fast is it?
 *
 * Usage: stdiotest <file in a scratch directory>   (creates and deletes it)
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <proto/dos.h>

unsigned int Amiga_Micros(void);

/* amiga_time.cpp calls it if timer.device cannot be opened. */
void Sys_Error(const char *fmt, ...)
{
	printf("%s", fmt);
	exit(20);
}

#define SIZE (1300 * 1024)

static unsigned char *data;

static int Byte(long i)
{
	return (int)((i * 7 + (i >> 9)) & 0xff);
}

/* Write SIZE bytes in the savegame's pattern: 4 byte headers, then a chunk. */
static int WriteFile(const char *name, int bufsize, unsigned int *us)
{
	FILE *f = fopen(name, "wb");
	long pos = 0;
	unsigned int t;

	if (!f)
		return 0;
	if (bufsize)
		setvbuf(f, NULL, _IOFBF, bufsize);

	t = Amiga_Micros();
	while (pos < SIZE)
	{
		long chunk = 4;

		if ((pos / 4) % 3 == 2)
			chunk = 3000;
		if (pos + chunk > SIZE)
			chunk = SIZE - pos;
		if (fwrite(data + pos, 1, chunk, f) != (size_t)chunk)
		{
			fclose(f);
			return 0;
		}
		pos += chunk;
	}
	fclose(f);
	*us = Amiga_Micros() - t;
	return 1;
}

/* Read it back the same way; after every header, seek back over it and read
   it again, as SG_Read does when it peeks at a chunk id. */
static long ReadFile(const char *name, int bufsize, unsigned int *us)
{
	static unsigned char buf[4096];
	FILE *f = fopen(name, "rb");
	long pos = 0, bad = 0;
	unsigned int t;

	if (!f)
		return -1;
	if (bufsize)
		setvbuf(f, NULL, _IOFBF, bufsize);

	t = Amiga_Micros();
	while (pos < SIZE)
	{
		long chunk = 4, i;

		if ((pos / 4) % 3 == 2)
			chunk = 3000;
		if (pos + chunk > SIZE)
			chunk = SIZE - pos;

		if (fread(buf, 1, chunk, f) != (size_t)chunk)
		{
			bad++;
			break;
		}
		if (chunk == 4)
		{
			fseek(f, -4, SEEK_CUR);
			if (ftell(f) != pos)
				bad++;
			if (fread(buf, 1, 4, f) != 4)
			{
				bad++;
				break;
			}
		}
		for (i = 0; i < chunk; i++)
			if (buf[i] != Byte(pos + i))
				bad++;
		pos += chunk;
	}
	fclose(f);
	*us = Amiga_Micros() - t;
	return bad;
}

int main(int argc, char **argv)
{
	static const int sizes[] = { 0, 65536 };
	int s, failed = 0;
	long i;

	if (argc < 2)
	{
		printf("Usage: stdiotest <scratch file>\n");
		return 20;
	}

	data = (unsigned char *)malloc(SIZE);
	if (!data)
		return 20;
	for (i = 0; i < SIZE; i++)
		data[i] = (unsigned char)Byte(i);

	for (s = 0; s < 2; s++)
	{
		unsigned int wus = 0, rus = 0;
		long bad;

		if (!WriteFile(argv[1], sizes[s], &wus))
		{
			printf("buffer %d: write failed\n", sizes[s]);
			failed = 1;
			continue;
		}
		bad = ReadFile(argv[1], sizes[s], &rus);
		printf("buffer %6d: write %u ms, read with seek back %u ms, %ld wrong\n",
			sizes[s], wus / 1000, rus / 1000, bad);
		if (bad)
			failed = 1;
	}

	DeleteFile((CONST_STRPTR)argv[1]);
	free(data);
	printf(failed ? "FAILED\n" : "PASSED\n");
	return failed ? 10 : 0;
}
