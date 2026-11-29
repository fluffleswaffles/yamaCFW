// checks yamaflash's cfwmod.js against mkrofs2.py: same rofs2 image, and the fpsx keeps the base's crc
//   node tools/jscheck.mjs MODULE_DIR BASE.rofs2.fpsx PYTHON_BUILT.rofs2.fpsx [JS_OUT.fpsx]
import {readdir, readFile, writeFile} from "node:fs/promises";
import {dirname, join, relative, resolve} from "node:path";
import {fileURLToPath, pathToFileURL} from "node:url";

const here=dirname(fileURLToPath(import.meta.url));
const yf=resolve(process.env.YAMAFLASH ?? join(here, "../../yamaflash"));
const {extractCookerImage, inspectCooker}=await import(pathToFileURL(join(yf, "browser/fwcooker.js")));
const {buildCfwRofs2, loadModule}=await import(pathToFileURL(join(yf, "browser/cfwmod.js")));
const {crc32}=await import(pathToFileURL(join(yf, "browser/crc32.js")));

const [modDir, baseFpsx, pyFpsx, out]=process.argv.slice(2);
if(!pyFpsx){console.error("usage: node tools/jscheck.mjs MODULE_DIR BASE.rofs2.fpsx PYTHON_BUILT.rofs2.fpsx [JS_OUT.fpsx]"); process.exit(2);}
const blob=async (p)=>new Blob([await readFile(p)]);
async function image(fpsx){
	const g=(await inspectCooker(fpsx)).groups.find(({repack_error})=>!repack_error);
	const b=new Uint8Array(await (await extractCookerImage(fpsx, g.index)).arrayBuffer());
	let n=b.length;
	while(n && b[n-1]===0xff){n--;}
	return b.subarray(0, n);
}

const files=new Map();
for(const f of await readdir(modDir, {recursive: true, withFileTypes: true})){
	if(f.isFile()){files.set(relative(modDir, join(f.parentPath, f.name)), await blob(join(f.parentPath, f.name)));}
}
const src=await blob(baseFpsx);
const t0=Date.now();
const {fpsx, crc32: want, report}=await buildCfwRofs2(src, await loadModule(files));
const ms=Date.now()-t0;
const js=await image(fpsx), py=await image(await blob(pyFpsx));
const got=await crc32(fpsx);
if(out){await writeFile(out, new Uint8Array(await fpsx.arrayBuffer()));}
console.log("js: +%d ~%d in %d ms, image %d bytes, fpsx crc %s (base %s); python image %d bytes",
	report.added.length, report.replaced.length, ms, js.length, got.toString(16), want.toString(16), py.length);
const first=js.findIndex((v, i)=>v!==py[i]);
if(js.length!==py.length || first!==-1){console.log("DIFFERENT image, first at 0x%s", (first<0 ? Math.min(js.length, py.length) : first).toString(16)); process.exit(1);}
if(got!==want){console.log("DIFFERENT crc"); process.exit(1);}
console.log("identical image, crc kept");
