/* SPDX-License-Identifier: GPL-3.0-or-later
 * Exercise the shipped, fully offline HTML, including native touch dispatch. */
'use strict';
const assert = require('node:assert/strict');
const path = require('node:path');
const fs = require('node:fs/promises');
const {pathToFileURL} = require('node:url');
const {chromium} = require('playwright-core');
const preview = pathToFileURL(path.resolve(__dirname, '../preview/index.html')).href;
const options = {headless: true};
if (process.env.CHROMIUM) options.executablePath = process.env.CHROMIUM;
const tests = [];
async function check(width, height, mobile) {
    const browser = await chromium.launch(options);
    try {
        const context = await browser.newContext({
            viewport: {width,height}, hasTouch: mobile, isMobile: mobile, offline:true
        });
        const page = await context.newPage();
        page.setDefaultTimeout(16000);
        const errors = [], requests = [];
        page.on('pageerror', e => errors.push(e.message));
        page.on('request', r => {if (!r.url().startsWith('file:')) requests.push(r.url().slice(0,40));});
        await page.goto(preview);
        await page.waitForFunction(()=>document.querySelectorAll('#hits .hit').length===7);
        const state = i => page.evaluate(i=>app.status(i),i);
        const key = async name => {
            const b=page.locator('#hits').getByRole('button',{name,exact:typeof name==='string'});
            const n=await state(6);
            if(mobile) await b.tap(); else await b.click();
            assert.equal(await state(6),n+1,'Exactly one control action per tap on '+name);
        };
        const rows = async ()=>page.evaluate(()=>app.status(11));
        const loc = await page.locator('#display').boundingBox();
        assert(loc.width > loc.height && loc.width <= width);
        assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth),width);
        assert.equal(await state(1),0);
        assert.equal(await state(0),320);
        assert.equal(await state(16),1);
        assert.equal(await page.locator('#failure').isVisible(),false);
        if(process.env.SCREENSHOTS){
            await fs.mkdir(process.env.SCREENSHOTS,{recursive:true});
            await page.screenshot({path:path.join(process.env.SCREENSHOTS,'preview-'+width+'.png'),fullPage:true});
        }
        await key('Freeze');
        const paused=await rows();
        await key('Level +');
        assert.equal(await state(3),18);
        await key('Level -');
        await key(/Scale/);
        assert.equal(await state(4),60);
        assert.equal(await state(3),16);
        assert.equal(await rows(),paused);
        await key(mobile?'Resume':'Resume');
        await page.waitForFunction(last=>app.status(11)>last,paused);
        const press=mobile?page.touchscreen.tap.bind(page.touchscreen):page.mouse.click.bind(page.mouse);
        await press(loc.x+loc.width*.25,loc.y+loc.height*.38);
        assert.equal(await state(8),1);
        assert.equal(await state(5),1);
        assert.equal(await state(17),2440000);
        await key('Resume');
        await key('Buttons Hide');
        assert.equal(await state(22),1);
        assert.equal(await page.locator('#hits .hit').count(),1);
        await key('Buttons Show');
        assert.equal(await state(22),0);
        assert.equal(await page.locator('#hits .hit').count(),7);
        await key('Menu'); await key('Settings');
        await key(/Rotation/);
        assert.equal(await state(0),240);
        await key(/Rotation/);await key(/Rotation/);await key(/Rotation/);
        assert.equal(await state(0),320);
        await key('Spectrum');
        await key('Menu');await key('Recording');await key('Record SD');
        assert.equal(await state(7),2);
        await page.waitForFunction(()=>app.file_size()>=304*4);
        await key('Menu');await key('Recording');await key('Stop');
        assert.equal(await state(7),0);
        await page.locator('#toolslabel').click();
        const download=page.waitForEvent('download');
        await page.locator('#download').click();
        const f=await download;
        const contents=await fs.readFile(await f.path());
        assert.equal(contents.length%304,0);
        assert.equal(contents.toString('ascii',0,4),'RFS1');
        assert.equal(contents[30]&8,8);
        const upload=buffer=>page.locator('#import').setInputFiles({name:'RF0001.RFS',mimeType:'application/octet-stream',buffer});
        const broken=Buffer.from(contents);
        broken[76]^=128;
        await upload(broken);
        await page.waitForFunction(()=>document.querySelector('#message').textContent.startsWith('Open failed'));
        assert.equal(await state(1),0);
        await upload(contents);
        await page.waitForFunction(()=>app.status(1)===1);
        assert.equal(await state(16),1);
        await key('1x');
        assert.equal(await state(20),2);
        await key('Rewind');
        await key('Live');
        assert.equal(await state(1),0);
        await page.locator('#card').click();
        assert.equal(await state(15),1);
        await page.locator('#card').click();
        await page.locator('#memory').click();
        assert.equal(await state(14),1);
        await page.locator('#bad').click();
        assert.equal(await state(13),1);
        await page.locator('#reset').click();
        assert.equal(await state(14),0);
        await page.locator('#boot').click();
        assert.equal(await state(5),1);
        await page.keyboard.press('Escape');
        assert.equal(await state(5),0);
        assert.equal(await state(2),0);
        assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth),width);
        assert.deepEqual(errors,[]);
        assert.deepEqual(requests,[]);
        tests.push(width+'x'+height+' '+(mobile?'touch':'mouse'));
    } finally {await browser.close();}
}
(async()=>{
    await check(1440,940,false);
    await check(393,852,true);
    console.log('Offline WASM tests passed at '+tests.join(' and '));
})().catch(err=>{console.error(err);process.exitCode=1;});
