// Plays every ensemble on the browser page, before and after turning Link on, and fails on a page error or if the number of voices changes.
//   NODE_PATH=$(npm root -g) node tools/ensembles.cjs [build-web/web/flute.html] [screenshot-prefix]      needs playwright with Chromium
// Link once left the Poly players of Flute Choir one note of their chords (docs/PLAN.md, PR 11).
const { chromium } = require("playwright"), path = require("path"), fs = require("fs");
(async () => {
  const [file = "build-web/web/flute.html", shots] = process.argv.slice(2), browser = await chromium.launch();
  const names = fs.readdirSync(path.join(__dirname, "../multis")).map(f => JSON.parse(fs.readFileSync(path.join(__dirname, "../multis", f))).name);
  let failed = false;
  for (const name of names) {
    const context = await browser.newContext({ viewport: { width: 1400, height: 900 } }), page = await context.newPage(), errors = [];
    page.on("pageerror", e => errors.push(e.message));
    await page.goto("file://" + path.resolve(file));
    await page.waitForTimeout(1500);
    await page.mouse.click(5, 400);   // sound needs a click first
    const menu = page.locator("select").first(), sounds = await menu.locator("option").allTextContents();
    await menu.selectOption({ index: sounds.indexOf(name) });
    await page.waitForTimeout(2000);
    const voices = async () => {   // four keys at once
      for (const k of "adgj") await page.keyboard.down(k);
      await page.waitForTimeout(900);
      const n = await page.evaluate(() => (document.body.innerText.match(/\d+ voices?\b/) || ["none"])[0]);
      for (const k of "adgj") await page.keyboard.up(k);
      await page.waitForTimeout(2500);
      return n;
    };
    const before = await voices();
    await page.locator(".pop-toggle-link").first().click();
    await page.waitForTimeout(700);
    const linked = await voices();
    if (shots) await page.screenshot({ path: `${shots}-${name.replace(/ /g, "-")}.png` });
    if (before !== linked || before === "none") errors.push("the voices changed");
    console.log(`${name}: ${before}, linked ${linked} ${errors.length ? "FAILED: " + errors.join("; ") : "OK"}`);
    failed ||= errors.length > 0;
    await context.close();
  }
  await browser.close();
  process.exit(failed ? 1 : 0);
})();
