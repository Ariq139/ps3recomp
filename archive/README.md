# Historical archive

This directory contains pre-existing, tracked development artifacts moved out of active source paths. It is not a runtime, build, test or packaging input.

| Location | Contents |
| --- | --- |
| [reviews/](reviews/) | Historical Windows source-review dump and two failed-launch stderr logs |
| [hotpath-backups/](hotpath-backups/) | October 25, 2026 hot-path backup snapshot, including its original manifest and source-relative file layout |

All relocated files retain their original Git blob contents. The old locations were `ps3recomp_windows_review.txt`, `tools/stderr_revert2.txt`, `tools/stderr_vt1.txt`, and `.ps3recomp_hotpath_backups/`. The backup manifest's original source root and baseline/patched hashes are historical; it is not a current checkout configuration. If an external restore script expects the former directory, explicitly point it at the archive or copy the snapshot back to the expected local path. Review the recorded hashes before restoring anything.

Do not compile the archived source copies or treat this snapshot as the current implementation. New local review dumps and backup outputs should remain untracked. This relocation cleans the working tree layout; it does not remove historical data or reduce Git object storage.
