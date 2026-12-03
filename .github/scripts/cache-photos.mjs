import { readFile, mkdir, writeFile } from "node:fs/promises";
import { createHash } from "node:crypto";

const details = JSON.parse(await readFile("static/details.json", "utf8"));
const directory = "photo-pack";
await mkdir(directory + "/photos", { recursive: true });
const urls = [...new Set(Object.values(details).flatMap(item => item.images))];
const saved = new Map();
let index = 0;
async function download() {
  while (index < urls.length) {
    const url = urls[index++];
    try {
      const response = await fetch(url, { signal: AbortSignal.timeout(9000) });
      if (!response.ok) continue;
      const data = Buffer.from(await response.arrayBuffer());
      if (data.length < 500 || data.length > 5000000) continue;
      const ext = data.readUInt16BE(0) === 0xffd8 ? "jpg" :
        data.subarray(0, 8).toString("hex") === "89504e470d0a1a0a" ? "png" :
        data.toString("ascii", 8, 12) === "WEBP" ? "webp" : null;
      if (!ext) continue;
      const name = createHash("sha256").update(url).digest("hex").slice(0,24) + "." + ext;
      await writeFile(directory + "/photos/" + name, data);
      saved.set(url, "/static/photos/" + name);
    } catch { /* Keep the original URL available for a browser retry. */ }
  }
}
await Promise.all(Array.from({ length: 10 }, download));
let covered = 0;
for (const item of Object.values(details)) {
  if (item.images.some(url => saved.has(url))) covered++;
  item.images = [...item.images.filter(url => saved.has(url)).map(url => saved.get(url)),
                 ...item.images.filter(url => !saved.has(url))];
}
await writeFile(directory + "/details.json", JSON.stringify(details));
console.log("Offline photographs: " + saved.size + "/" + urls.length + " URLs, " + covered + "/" + Object.keys(details).length + " models.");
