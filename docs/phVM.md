# phVM: Native Bytecode Virtual Machine

phOS includes a ported, custom stack-based bytecode virtual machine called **phVM**, allowing it to execute scripts efficiently either on a host machine or natively within phOS ring-3.

## The phVM Toolchain

The system consists of two primary components:

### 1. The Compiler (`phc.c`)
- **Language**: Compiles `.ph` source code files.
- **Architecture**: A single-pass compiler that generates `.pbc` bytecode.

### 2. The Interpreter (`phvm.c`)
- **Execution**: A stack-based bytecode interpreter that executes `.pbc` files.
- **Types Supported**: `int64`, `float64`, `string`, `array`, `function`, and `nil`.
- **Operations**: Includes arithmetic, comparison, logic, jumps, function calls, and a suite of built-in functions.
- **Dynamic Arrays**: Arrays are dynamic and their lifecycles are tracked by the internal Garbage Collector (GC).

## Garbage Collection (GC)

phVM utilizes a custom ownership-by-creation garbage collection mechanism.
- All dynamically allocated arrays and overflow strings are tracked in internal arrays (`gc_arrays[]` and `gc_strings[]`).
- When the VM shuts down via `ph_vm_cleanup()`, these tracked allocations are freed, effectively eliminating memory leaks during execution.
- *Known Limitation*: The GC is not reference-counted. Copying an array value and modifying it via `ARRAY_SET` on the copy will mutate the original array because there is no copy-on-write functionality yet.

## Cross-Platform Build

phVM is designed to be dual-targeted:
1. **Host Build (Windows/Linux)**: Can be compiled using a standard compiler on a development machine:
   ```sh
   clang phvm.c phc.c -o phvm.exe
   ./phvm.exe test.pbc
   ```
2. **phOS Target**: Can be compiled as a native ring-3 ELF for phOS by passing the `-DPHOS_TARGET` flag during compilation.
