# cgltf

Single-file glTF 2.0 parser (`cgltf.h`) from https://github.com/jkuhlmann/cgltf, version 1.15,
commit `360db1a95480fe102ae9c69b27c5d101167ff5ba`, unmodified. MIT, see `LICENSE`.

`cgltf.cpp` is projectM's: the one translation unit with the implementation, and a number parser
that does not depend on the host's locale (cgltf's default, `atof()`, does).

Used only by `src/libprojectM/MilkdropPreset/GltfMesh.cpp`, which reads the files `[pm_ext]`
`mesh_N_file` names. They are untrusted: do not call cgltf from anywhere else without the checks
`GltfMesh.cpp` makes first (`cgltf_validate()` does not catch integer overflow or misaligned data).
