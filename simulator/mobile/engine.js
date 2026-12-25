// No network, filesystem or WASI runtime is required. Settings and audio use
// memory buffers. File descriptors are unavailable to the renderer.
const unavailable = () => 8; // WASI EBADF
const {instance} = await WebAssembly.instantiate(Uint8Array.from(atob(wasm), c=>c.charCodeAt(0)), {
  wasi_snapshot_preview1: {
    fd_read:unavailable, fd_write:unavailable, fd_seek:unavailable, fd_close:unavailable, fd_fdstat_get:unavailable
  }
});
const tree = instance.exports;
tree._initialize();
const ints = (ptr,n) => new Int32Array(tree.memory.buffer,ptr,n);
