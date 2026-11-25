/* SPDX-License-Identifier: BSD-2-Clause
 * libarchive's 7-Zip reader, unchanged, with one accessor appended: how much memory the decoders of the archive's folders will
 * need (LZMA / LZMA2 dictionary, PPMd model), read from the headers that were already parsed. libarchive does not expose coder
 * properties, and the manager must refuse an archive that asks for more memory than the PC can give before decoding anything.
 * The pinned tree (cmake/ArchivePins.cmake) is the only one this is written against. */
#include "archive_read_support_format_7zip.c"

unsigned long long desmm_7z_decoder_memory(struct archive *_a)
{
	struct archive_read *a = (struct archive_read *)_a;
	struct _7zip *zip;
	unsigned long long worst = 0;
	size_t f, c;

	if (a == NULL || a->format == NULL || a->format->data == NULL)
		return 0;
	zip = (struct _7zip *)a->format->data;
	if (zip->si.ci.folders == NULL)
		return 0;
	for (f = 0; f < (size_t)zip->si.ci.numFolders; f++) {
		unsigned long long sum = 0;
		struct _7z_folder *fo = &zip->si.ci.folders[f];
		for (c = 0; c < fo->numCoders && fo->coders != NULL; c++) {
			struct _7z_coder *co = &fo->coders[c];
			if (co->properties == NULL)
				continue;
			if (co->codec == _7Z_LZMA && co->propertiesSize >= 5) {
				sum += archive_le32dec(co->properties + 1);
			} else if (co->codec == _7Z_LZMA2 && co->propertiesSize >= 1) {
				unsigned b = co->properties[0];
				sum += (b >= 40) ? 0xFFFFFFFFull : ((unsigned long long)(2 | (b & 1)) << (b / 2 + 11));
			} else if (co->codec == _7Z_PPMD && co->propertiesSize >= 5) {
				sum += archive_le32dec(co->properties + 1);
			}
		}
		if (sum > worst)
			worst = sum;
	}
	return worst;
}
