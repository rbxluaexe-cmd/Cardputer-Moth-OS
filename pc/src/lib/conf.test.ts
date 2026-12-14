import { test } from "node:test";
import assert from "node:assert/strict";
import { checkConf, confTemplate, MOTH_THEME, parseColour, parseConf, parseThemeText, themeFileName, themeText } from "./conf.ts";

test("parseConf: comments, colours, CRLF, BOM, lines without '='", () => {
  const l = parseConf("﻿# top\r\n\r\nBoot.Screen = log  # verbose\r\nled.sd=#ff0000 # red\nnot a pair\nkey = a#b\n");
  assert.deepEqual(l, [
    { line: 3, key: "boot.screen", value: "log" },
    { line: 4, key: "led.sd", value: "#ff0000" },
    { line: 5, key: null, value: "not a pair" },
    { line: 6, key: "key", value: "a#b" },
  ]);
});

test("parseColour", () => {
  assert.equal(parseColour("#FF8000"), 0xff8000);
  assert.equal(parseColour("0x123456"), 0x123456);
  assert.equal(parseColour("#0f0"), 0x00ff00);
  assert.equal(parseColour("Purple"), 0xa020f0);
  assert.equal(parseColour("#12345"), null);
  assert.equal(parseColour("redd"), null);
});

test("checkConf finds what the device would reject", () => {
  const r = checkConf("boot.screen = log\nled.brightness = 150\nled.ir = purple\nfoo = 1\nclock.24h = maybe\ntheme = ../x\nsound.volume = 40%\n");
  assert.equal(r.applied, 3);
  assert.deepEqual(r.problems.map((p) => p.line), [2, 4, 5, 6]);
  assert.match(r.problems[1].message, /unknown key foo/);
});

test("the template is a valid file that sets every key", () => {
  const r = checkConf(confTemplate());
  assert.deepEqual(r.problems, []);
  assert.equal(r.applied, 22);
});

test("themes round-trip and get safe file names", () => {
  const t = { name: "Ocean Night", colours: { ...MOTH_THEME, accent: "#00d0ff" }, radius: 10, pattern: "none" as const };
  const back = parseThemeText(themeText(t));
  assert.equal(back.name, "Ocean Night");
  assert.equal(back.colours.accent, "#00D0FF");
  assert.equal(back.radius, 10);
  assert.equal(back.pattern, "none");
  assert.equal(themeFileName("Ocean Night!"), "ocean-night");
  assert.equal(themeFileName("Café / Crème"), "cafe-creme");
  assert.equal(themeFileName("///"), "");
  assert.equal(themeFileName("a".repeat(40)).length, 23);
});
