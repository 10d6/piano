// The piano's own part of the multis in the page, in Chromium (the kit tests the rest): the
// counter multis are in the sound menu and show their Counter; Link starts with Strike Point,
// Sustain and Unison; a shared knob moves every voice that follows it; an unlinked voice keeps
// its own. Saves a screenshot with Link on.
//
//   node tools/measure/multi-page.cjs build-web/web/piano.html [out.png]
const path = require("path");
const { chromium } = require("playwright");

const LINKED = ["tone.strikepoint", "string.sustain", "string.unison"];
const COUNTERS = { "Counter Voice": "Above", "Counter Bass": "Below", "Counter Melody": "Melody" };

(async () => {
  const [html, png = "multi-page.png"] = process.argv.slice(2);
  const b = await chromium.launch({ args: ["--autoplay-policy=no-user-gesture-required"] });
  const p = await b.newPage({ viewport: { width: 1440, height: 1000 } });
  let bad = 0;
  const check = (ok, what, detail) => {
    if (!ok) bad++;
    console.log(`  ${ok ? "PASS" : "FAIL"}  ${what}${ok || detail === undefined ? "" : " " + JSON.stringify(detail)}`);
  };
  const errs = [];
  p.on("console", (m) => { if ((m.type() === "error" || m.type() === "warning") && !/ERR_|fonts\.g/.test(m.text())) errs.push(m.text()); });
  p.on("pageerror", (e) => errs.push(String(e)));
  await p.goto("file://" + path.resolve(html));
  await p.waitForFunction(() => window.synthkit && window.synthkit.model);
  const ev = (f, a) => p.evaluate(f, a);
  const both = (id) => ev((i) => [0, 1].map((v) => window.synthkit.model.getIn(v, i)), id);

  await ev(() => window.synthkit.prefs.set({ warnUnsaved: false }));
  for (const [name, mode] of Object.entries(COUNTERS)) {
    await p.selectOption(".sound-select", `m:factory:multis/${name.toLowerCase().replace(" ", "-")}.json`);
    await p.waitForTimeout(300);
    await p.locator(".voice-tab-name").nth(1).click();
    await p.waitForTimeout(150);
    const shown = await ev(() => document.querySelector(".voice-strip .voice-counter").selectedOptions[0].textContent.trim());
    check(shown === mode, `${name}: its second voice's strip shows Counter ${mode}`, shown);
  }

  await p.click(".multi-tab .pop-toggle-link");
  await p.waitForTimeout(150);
  const bar = await ev(() => [...document.querySelectorAll(".link-item")].map((e) => e.dataset.link));
  check(bar.join() === LINKED.join(), "Link starts with Strike Point, Sustain and Unison", bar);
  for (const id of LINKED) {
    const was = await both(id);
    await p.focus(`.link-item[data-link="${id}"] .knob-dial`);
    for (let i = 0; i < 4; i++) await p.keyboard.press("ArrowUp");
    await p.waitForTimeout(80);
    const now = await both(id);
    check(now[0] === now[1] && now[0] > was[0], `${id}: the shared knob moves both voices`, { was, now });
  }
  await p.locator('.link-item[data-link="string.sustain"] .link-dot').nth(1).click();
  const was = await both("string.sustain");
  await p.focus('.link-item[data-link="string.sustain"] .knob-dial');
  for (let i = 0; i < 4; i++) await p.keyboard.press("ArrowUp");
  await p.waitForTimeout(80);
  const now = await both("string.sustain");
  check(now[0] > was[0] && now[1] === was[1], "an unlinked voice keeps its own Sustain", { was, now });
  await p.screenshot({ path: png });
  check(!errs.length, "nothing on the console", errs);
  console.log(`screenshot: ${png}`);
  await b.close();
  process.exit(bad ? 1 : 0);
})();
