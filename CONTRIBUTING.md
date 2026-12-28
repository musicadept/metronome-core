# Contributing

This repository is a one-way export. The engine is developed in our internal
repository, together with the MusicAdept app, and copied here when the engine,
the examples, the build scripts or the tests change.

**Welcome:** bug reports, wrong or unclear documentation, results from other
platforms and compilers, and cases that reproduce a problem.

**Not yet:** pull requests. We have no process so far for bringing outside
changes back into the internal source and crediting them properly. Please open
an issue instead of sending a patch.

A useful bug report has:

- the commit or release you used;
- operating system, compiler and version (or browser and version);
- sample rate, tempo, meter and step table;
- what you expected and what you got. Frame numbers help most: the engine is
  deterministic, so a short program that prints beat offsets is usually enough.

For timing results from another machine, please attach the tables that
`bench/offline/run.sh` writes. It prints their directory at the end.
