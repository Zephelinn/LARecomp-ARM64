# XenosRecomp for the kit

The kit's `tools/XenosRecomp.exe` is [mzzvxm/LAR-XenosRecomp](https://github.com/mzzvxm/LAR-XenosRecomp) at
`6177a03` with `lar-xenosrecomp-6177a03.patch` (shader pack v8 output, `--pack`, the shader identity hash shared with
`src/native_gfx/shader_identity.cpp`). Built with `XENOS_RECOMP_DXIL=OFF` (SPIR-V only):

```
git clone https://github.com/mzzvxm/LAR-XenosRecomp lxr && git -C lxr checkout 6177a03
git -C lxr submodule update --init --recursive
git -C lxr apply ../lar-xenosrecomp-6177a03.patch
cmake -S lxr -B build/lxr-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DXENOS_RECOMP_DXIL=OFF
ninja -C build/lxr-win XenosRecomp
```
