"use strict";

// Rebuild after extracting npm packs esptool-js@0.7.1 and js-md5@0.8.3.
const fs = require("node:fs");
const path = require("node:path");
const { createHash } = require("node:crypto");

const [espDir, md5Dir] = process.argv.slice(2);
if (!espDir || !md5Dir) {
  throw new Error("Usage: node tools/build-wordbox-standalone.js <esptool-js package dir> <js-md5 package dir>");
}

const source = path.join(__dirname, "..", "site", "wordbox", "stats");
const read = filename => fs.readFileSync(filename, "utf8");
// A UTF-8 BOM is consumed when a stylesheet loads as a file, but not inside <style>.
const fromPage = filename => read(path.join(source, filename)).replace(/^\uFEFF/, "");

function checkedFile(dir, filename, expected) {
  const contents = fs.readFileSync(path.join(dir, filename));
  if (createHash("sha256").update(contents).digest("hex") !== expected) {
    throw new Error("Unexpected version or contents in " + filename);
  }
  return contents.toString("utf8");
}

const esp = checkedFile(espDir, "bundle.js", "d6a4b0b7c9b747a7370cfa976164a962f56332d5faa7c3b45cdb95a2a8b1d456");
const md5 = checkedFile(md5Dir, "build/md5.min.js", "6164d009d3fcf65edd5c47c4b76a0d0580dea4bce929eec89bec744fdec10e15");
const embeddedEsp = JSON.stringify(esp).replaceAll("<", "\\u003c");
const bootstrap = [
  "const wordBoxEspReady = (() => {",
  "  const url = URL.createObjectURL(new Blob([" + embeddedEsp + "], { type: 'text/javascript' }));",
  "  return import(url).finally(() => URL.revokeObjectURL(url));",
  "})();",
  "void wordBoxEspReady.catch(() => {});"
].join("\n");

const assets = ["data.js", "device.js", "serial.js", "stats.js"].map(fromPage);
function script(contents) {
  return "<script>\n" + contents.replace(/<\/script/gi, "<\\/script") + "\n</script>";
}
function replace(html, token, replacement) {
  if (!html.includes(token)) throw new Error("Missing page template token: " + token);
  return html.replace(token, () => replacement);
}

let html = fromPage("index.html");
const csp = "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; script-src 'unsafe-inline' blob:; style-src 'unsafe-inline'; object-src 'none'; base-uri 'none'\">";
html = replace(html, "<head>", "<head>\n  " + csp);
html = replace(html, '  <link rel="stylesheet" href="stats.css">', "<style>\n" + fromPage("stats.css") + "\n</style>");
for (const filename of ["data.js", "stats.js"]) {
  html = replace(html, '  <script src="' + filename + '" defer></script>', "");
}
const notice = [
  "Espressif esptool-js 0.7.1 (Apache-2.0), https://github.com/espressif/esptool-js",
  read(path.join(espDir, "LICENSE")),
  "js-md5 0.8.3 (MIT), https://github.com/emn178/js-md5",
  read(path.join(md5Dir, "LICENSE.txt"))
].join("\n").replaceAll("-->", "-- >");
html = replace(html, "</body>", "<!--\n" + notice + "\n-->\n" +
  [bootstrap, md5, ...assets].map(script).join("\n") + "\n</body>");
const output = path.join(source, "wordbox-stats.html");
fs.writeFileSync(output, html, "utf8");
console.log("Built " + path.relative(process.cwd(), output));
