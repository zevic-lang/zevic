// Runs a Zevic WebAssembly module (zevicc --target wasm32) under Node: node wasm_host.js module.wasm [export [args...]]
// It gives the module the imports of the runtime (see runtime/zevic_rt_wasm.c) and calls `main` or the export.
const fs = require("fs");
const file = process.argv[2];
const entry = process.argv[3] || "main";
const out = { 1: [], 2: [] };
let memory;
class Exit extends Error { constructor(code) { super("exit " + code); this.code = code; } }
const flush = () => {
    for (const fd of [1, 2]) {
        if (out[fd].length) (fd === 1 ? process.stdout : process.stderr).write(Buffer.concat(out[fd]));
        out[fd] = [];
    }
};
const imports = {
    math: Math,
    zevic: {
        write(fd, p, n) { out[fd].push(Buffer.from(new Uint8Array(memory.buffer, p, n))); },
        exit(code) { throw new Exit(code); },
        time_ns() { return process.hrtime.bigint(); },
    },
};
WebAssembly.instantiate(fs.readFileSync(file), imports).then(({ instance }) => {
    memory = instance.exports.memory;
    let code = 0;
    try {
        const args = process.argv.slice(4).map(Number);
        const r = instance.exports[entry](...(entry === "main" ? [0, 0] : args));
        if (entry === "main") code = r;
        else if (r !== undefined) console.log(String(r));
    } catch (e) {
        if (e instanceof Exit) code = e.code;
        else { flush(); throw e; }
    }
    flush();
    process.exit(code);
});
