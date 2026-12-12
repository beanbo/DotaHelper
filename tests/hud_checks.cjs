// Pass a playwright-core module path and the port of the disposable test server.
const { chromium } = require(process.argv[2]);
const assert = require("node:assert/strict");
const path = require("node:path");
const fs = require("node:fs");
const port = Number(process.argv[3]);
const base = "http://127.0.0.1:" + port;
const web = path.resolve(__dirname, "../web");
const candidates = [process.env.CHROME_PATH, "C:/Program Files/Google/Chrome/Application/chrome.exe",
                    "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"];
const record = label => console.log("PASS " + label);
(async () => {
    const browser = await chromium.launch({executablePath:candidates.find(p=>p && fs.existsSync(p)),headless:true,
        args:["--disable-background-networking"]});
    try {
        const ctx = await browser.newContext({viewport:{width:390,height:844},isMobile:true,hasTouch:true,locale:"en-US"});
        const page = await ctx.newPage(), other = await ctx.newPage();
        const errors = [];
        for (const p of [page,other]) {
            p.on("pageerror",error=>errors.push(error.message));
            await p.goto(base);
            await p.waitForFunction(()=>state.heroes.length===31 && state.ws?.readyState===WebSocket.OPEN);
        }
        const post = (route,data) => ctx.request.post(base+route,{data}).then(r=>r.json());
        await post("/api/state/reset",{keep_hero:false});
        await page.locator('[data-tab="build"]').click();
        const tile=page.locator('button.hero-tile[data-value="axe"]');
        await tile.focus();
        await page.keyboard.press("Enter");
        await page.waitForFunction(()=>state.heroDetail?.hero?.id==="axe" || state.run?.hero_id==="axe" && state.heroDetail && !document.getElementById("poolCard").classList.contains("hidden"));
        assert.equal(await page.locator("[onclick],[onchange],[onerror]").count(),0);
        const checked=await page.evaluate(()=>[...document.querySelectorAll("[data-action]")].every(e=>Object.hasOwn(hudActions,e.dataset.action)));
        assert(checked);record("R05 event delegation uses fixed actions and DOM data");
        const meta=await page.locator('meta[name="viewport"]').getAttribute("content");
        assert(!/user-scalable=no|maximum-scale=1/.test(meta));
        await page.locator("button.strat-card").first().focus();await page.keyboard.press("Enter");
        await page.waitForFunction(()=>!!state.run.strategy_id);
        record("R50 mobile zoom and keyboard hero/strategy selection");
        page.once("dialog", dialog=>dialog.accept());
        await page.locator("#btnResetRun").click();
        await page.waitForFunction(()=>!state.run.hero_id && state.heroDetail===null && document.getElementById("poolCard").classList.contains("hidden") && document.getElementById("strategiesCard").classList.contains("hidden"));
        record("R38 reset clears both hero cards");
        const delayed=new Map();
        await page.route("**/api/item/*",async route=>{
            const url=route.request().url();
            if(url.endsWith("item_sange"))await new Promise(resolve=>delayed.set("old",resolve));
            const response=await ctx.request.get(url);
            await route.fulfill({response});
        });
        await page.evaluate(()=>{openItemSheet("item_sange");});
        while(!delayed.has("old")) await new Promise(resolve=>setTimeout(resolve,10));
        await page.evaluate(()=>openItemSheet("item_heart"));
        const latest=await page.locator("#itemSheetBody").innerText();
        delayed.get("old")();
        await page.waitForTimeout(100);
        assert.equal(await page.locator("#itemSheetBody").innerText(),latest);
        await page.keyboard.press("Escape");record("R38 stale recipe response discarded");
        // Simulate a phone sleeping through a language setting change.
        await page.evaluate(()=>{state.ws.onclose=null;state.ws.close();});
        await page.waitForFunction(()=>state.ws.readyState===WebSocket.CLOSED);
        await post("/api/settings",{language:"ru"});
        await other.waitForFunction(()=>document.documentElement.lang==="ru");
        await page.evaluate(()=>connectWS());
        await page.waitForFunction(()=>state.settings.language==="ru" && document.documentElement.lang==="ru" && state.heroes.length===31);
        record("R40 reconnect restores server language and hero catalogue");
        const cards=await page.evaluate(()=>{
            const node=document.createElement("section");
            node.innerHTML=renderActiveChoiceHtml({screen_type:"shop",offers:[
                {name:"Jaw of the Vile",source:"limited_offer",kind:"souvenir",price:2808,verdict:"SKIP",priority_rank:7},
                {name:"Press The Attack",source:"shop_augment",kind:"augment",price:990,verdict:"CONSIDER",priority_rank:8},
                {name:"Unknown price",source:"shop_augment",kind:"augment",price:null,verdict:"CONSIDER",priority_rank:9},
                {name:"Boots",kind:"item",verdict:"SKIP",priority_rank:10}
            ]});
            return [...node.querySelectorAll(".offer-card")].map(c=>[c.textContent.trim(),!!c.closest("details")]);
        });
        assert(cards.some(([t,hidden])=>!hidden&&t.includes("Jaw of the Vile")&&t.includes("2808g")&&t.includes("Спецпредложение")));
        assert(cards.some(([t,hidden])=>!hidden&&t.includes("Примочка")&&t.includes("990g")));
        assert(cards.some(([t,hidden])=>!hidden&&t.includes("Проверь цену")));
        assert(cards.some(([t,hidden])=>hidden&&t.includes("Boots")));
        record("shop: visible limited and augment cards, explicit unknown price and collapsed ordinary skips");
        await post("/api/settings",{language:"en"});
        const live=await other.evaluate(()=>({ws:state.ws.readyState,scanning:state.scanning}));
        assert.equal(live.ws,1);assert.equal(live.scanning,false);
        const sample=process.env.DH_SAMPLE_FILE;
        if(sample) {
            const multipart={engine:"local",file:{name:"sample.jpg",mimeType:"image/jpeg",buffer:fs.readFileSync(sample)}};
            const response=await ctx.request.post(base+"/api/scan/upload",{multipart});
            assert.equal(response.status(),200);
            const data=await response.json();
            await other.waitForFunction(id=>state.run?.last_scan?.scan_id===id && !state.scanning, data.scan.scan_id);
            assert(!(await other.locator("#btnAskAi").isDisabled()));record("R25/R37 second WebSocket client receives completed scan and unlocks AI");
        }
        // Check an ordinary HTTP origin with intercepted, local resources.
        const lan=await browser.newContext({viewport:{width:390,height:844},isMobile:true});
        await lan.routeWebSocket("**/ws",()=>{});
        await lan.route("**/*",async r=>{
            const url=new URL(r.request().url()), name=url.pathname.slice(1)||"index.html";
            if(url.host!=="hud.test")return r.abort();
            if(url.pathname.startsWith("/api/"))return r.fulfill({response:await ctx.request.get(base+url.pathname)});
            if(!/^[a-zA-Z0-9._-]+$/.test(name) || !fs.existsSync(path.join(web,name)))return r.fulfill({status:404,body:""});
            return r.fulfill({path:path.join(web,name)});
        });
        const phone=await lan.newPage();
        await phone.goto("http://hud.test/");
        await phone.waitForFunction(()=>state.heroes.length===31);
        assert(!(await phone.evaluate(()=>isSecureContext)));
        assert(await phone.locator("#btnWakeLock").isDisabled());
        assert((await phone.locator("#wakeAvailability").textContent()).length>12);
        assert.equal(await phone.locator("#setApiKey,#setProxy,#btnRebuildDb").count(),0);
        record("R06/R36/R43 HTTP HUD explains Wake Lock and omits unavailable actions");
        await lan.close();
        assert.deepEqual(errors,[]);
        await ctx.close();
    } finally { await browser.close(); }
})().catch(err=>{console.error(err);process.exitCode=1;});
