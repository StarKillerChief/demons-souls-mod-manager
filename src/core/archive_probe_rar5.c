/* SPDX-License-Identifier: BSD-2-Clause
 * libarchive's RAR 5 reader, unchanged, with one accessor appended: the size of the decoding window the current file asked for
 * (libarchive itself refuses anything above 64 MB). See archive_probe_7z.c for why. */
#include "archive_read_support_format_rar5.c"

unsigned long long desmm_rar5_window_memory(struct archive *_a)
{
	struct archive_read *a = (struct archive_read *)_a;
	struct rar5 *rar5;

	if (a == NULL || a->format == NULL || a->format->data == NULL)
		return 0;
	rar5 = (struct rar5 *)a->format->data;
	return rar5->cstate.window_size > 0 ? (unsigned long long)rar5->cstate.window_size : 0;
}
