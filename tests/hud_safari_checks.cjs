// Pass Playwright Core, the disposable DotaHelper port, and optionally the LAN address.
const { webkit } = require(process.argv[2]);
const assert = require("node:assert/strict");
const http = require("node:http");
const lanHost = process.argv[4];
const authority = (lanHost || "127.0.0.1") + ":" + process.argv[3];
const base = "http://" + authority;

function post(route, data) {
    const body = JSON.stringify(data);
    return new Promise((resolve, reject) => {
        const request = http.request(base + route, {
            method: "POST",
            headers: { "Content-Type": "application/json", "Content-Length": Buffer.byteLength(body) },
            agent: false,
        }, response => {
            response.on("error", reject);
            response.on("end", () => {
                if (response.statusCode === 200) resolve();
                else reject(new Error(route + " returned " + response.statusCode));
            });
            response.resume();
        });
        request.on("error", reject);
        request.setTimeout(8000, () => request.destroy(new Error(route + " timed out")));
        request.end(body);
    });
}

function assertPolicy(response) {
    const connect = response.headers()["content-security-policy"]
        .split(";").map(directive => directive.trim())
        .find(directive => directive.startsWith("connect-src "));
    assert.equal(connect, "connect-src 'self' ws://" + authority + "/ws");
}

async function waitForHero(page, hero) {
    // The older Playwright build evaluates waitForFunction through unsafe-eval.
    // Use direct evaluation so the test runs with the production CSP.
    const deadline = Date.now() + 10000;
    do {
        const readyHero = await page.evaluate(() => state.heroes.length > 0 &&
            state.ws?.readyState === WebSocket.OPEN ? state.run?.hero_id : null);
        if (readyHero === hero) return;
        await new Promise(resolve => setTimeout(resolve, 100));
    } while (Date.now() < deadline);
    throw new Error("WebKit did not receive hero " + hero);
}

async function checkControls(page, width) {
    await page.setViewportSize({ width, height: 667 });
    const layout = await page.evaluate(() => {
        const measure = el => {
            const button = el.getBoundingClientRect();
            const range = document.createRange();
            range.selectNodeContents(el.querySelector(".hud-icon"));
            const icon = range.getBoundingClientRect();
            return {
                centered: Math.abs(icon.left + icon.right - button.left - button.right) <= 2 &&
                    Math.abs(icon.top + icon.bottom - button.top - button.bottom) <= 2,
                visible: button.left >= 0 && button.right <= innerWidth &&
                    button.top >= 0 && button.bottom <= innerHeight,
                size: Math.min(button.width, button.height),
                left: button.left,
            };
        };
        const wake = document.getElementById("btnWakeLock");
        const settings = document.getElementById("btnOpenSettings");
        const ai = document.getElementById("btnAskAi");
        const before = [measure(wake).left, measure(settings).left];
        state.live = { status: "in_game", enabled: true, paused: false };
        state.run.gold = 12500;
        state.run.lives = 3;
        renderHeader();
        const controls = [wake, settings, ai].map(measure);
        const after = [controls[0].left, controls[1].left];
        const dockTabs = [...document.querySelectorAll(".dock-tab")];
        const tabTops = new Set(dockTabs.map(tab => Math.round(tab.getBoundingClientRect().top)));
        const singleRow = dockTabs.length === 4 && tabTops.size === 1;
        const tabsFit = dockTabs.every(tab => {
            const bounds = tab.getBoundingClientRect();
            const range = document.createRange();
            range.selectNodeContents(tab.querySelector("[data-i18n]"));
            const text = range.getBoundingClientRect();
            return text.left >= bounds.left - 1 && text.right <= bounds.right + 1 &&
                text.top >= bounds.top - 1 && text.bottom <= bounds.bottom + 1;
        });
        setScanning(true);
        const busy = measure(ai);
        const busyIcon = ai.querySelector(".hud-icon").textContent;
        setScanning(false);
        return { before, after, controls, singleRow, tabsFit, busy, busyIcon, viewport: innerWidth };
    });
    assert.equal(layout.viewport, width);
    assert.deepEqual(layout.before, layout.after, "HUD counters shifted the top buttons");
    for (const control of [...layout.controls, layout.busy]) {
        assert(control.centered && control.visible && control.size >= 44, JSON.stringify(control));
    }
    assert.equal(layout.busy.left, layout.controls[2].left);
    assert.equal(layout.busyIcon, "⏳");
    assert(layout.singleRow, "all 4 dock tabs must fit on a single row");
    assert(layout.tabsFit, "a dock label overflowed its tab");
}

(async () => {
    const browser = await webkit.launch({ headless: true });
    try {
        const context = await browser.newContext({
            viewport: { width: 375, height: 667 }, deviceScaleFactor: 2,
            isMobile: true, hasTouch: true, locale: "ru-RU",
        });
        const page = await context.newPage();
        const errors = [];
        page.on("pageerror", error => errors.push(error.message));
        await page.addInitScript(() => {
            window.connectViolations = 0;
            document.addEventListener("securitypolicyviolation", event => {
                if (event.effectiveDirective === "connect-src") ++window.connectViolations;
            });
        });
        await post("/api/settings", { language: "ru" });
        await post("/api/state", { hero_id: "axe" });
        assertPolicy(await page.goto(base));
        await waitForHero(page, "axe");
        if (lanHost) {
            assert.deepEqual(await context.cookies([base]), []);
            assert.equal(await page.evaluate(async () => (await fetch("/api/desktop/status")).status), 403);
            console.log("PASS fresh WebKit opens LAN HUD with no session or approval");
        }
        await post("/api/state", { hero_id: "legion_commander" });
        await waitForHero(page, "legion_commander");
        await page.waitForLoadState("networkidle");
        assertPolicy(await page.reload());
        await waitForHero(page, "legion_commander");
        await post("/api/state", { hero_id: "axe" });
        await waitForHero(page, "axe");
        await page.waitForLoadState("networkidle");
        assert.equal(await page.evaluate(() => window.connectViolations), 0);
        assert.equal(await page.evaluate(() => document.getElementById("toast").textContent), "");
        console.log("PASS WebKit " + browser.version() + " receives updates before and after reload");
        for (const width of [375, 320]) await checkControls(page, width);
        assert.deepEqual(errors, []);
        console.log("PASS WebKit centers all three buttons and keeps labels inside the dock at 375px and 320px");
    } finally {
        await browser.close();
    }
})().catch(error => {
    console.error(error);
    process.exitCode = 1;
});
