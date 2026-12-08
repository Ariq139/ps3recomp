# Regression baselines

`lift_audit_baseline.txt` is the saved lift-structure census used by `tools/lift_audit.py` to detect increased anomaly counts across relifts. It is preserved byte-for-byte from its former `scratch/` location. The audit now uses this path by default; `--baseline` still accepts any explicit path. Do not update a reference merely to suppress a regression. Use `--update-baseline` only after reviewing the changed counts. Local test output, captures and ad-hoc diagnostics belong in ignored working directories, not here.
