// Runs the module of tests/cross/wasm_gc.zev: what the host keeps through a Handle survives the collections, and the
// garbage does not make the memory grow without end.  node wasm_gc.js gc.wasm
const fs = require("fs");
const imports = { math: Math, zevic: { write() {}, exit(c) { throw new Error("exit " + c); }, time_ns: () => process.hrtime.bigint() } };
WebAssembly.instantiate(fs.readFileSync(process.argv[2]), imports).then(({ instance }) => {
  const e = instance.exports;
  const h = e.build(2000);
  let ok = e.check(h) === 0;
  const rounds = 40;
  for (let r = 0; r < rounds; r++) {
    e.churn(20000); // about 0.6 MB of garbage each time
    e.zevic_gc_collect(); // between two calls from the host nothing of Zevic is active
    ok = ok && e.check(h) === 0;
  }
  const mb = e.memory.buffer.byteLength / 1048576;
  const small = mb < 8; // without collections the 40 rounds would need more than 24 MB
  console.log(ok && small ? "wasm gc ok (" + mb.toFixed(1) + " MB)" : "wasm gc WRONG kept=" + ok + " memory=" + mb.toFixed(1) + " MB");
  process.exit(ok && small ? 0 : 1);
});
