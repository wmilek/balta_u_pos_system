/* SPDX-License-Identifier: Apache-2.0
 *
 * Plays window.POS_DEMO (demo.js, written by docs/tools/record_demo.py) in
 * every element with data-pos-demo. A frame lists the rows of the 80x24
 * screen that changed, as runs of [style, text]; style is a set of bits:
 * 1 bold, 2 dim, 4 reverse.
 */
(function () {
  "use strict";

  var LINES = { "─": "rl", "│": "ud", "┌": "rd", "┐": "ld", "└": "ur",
                "┘": "ul", "├": "urd", "┤": "uld", "┬": "rdl", "┴": "url",
                "┼": "urdl" };

  function el(tag, cls, text) {
    var e = document.createElement(tag);
    if (cls) { e.className = cls; }
    if (text != null) { e.textContent = text; }
    return e;
  }

  /* Line-drawing characters are drawn, not printed: fonts disagree about
   * them, and a drawn line always meets the next cell. */
  function fillRow(row, runs) {
    row.textContent = "";
    runs.forEach(function (run) {
      var span = el("span", "pd-s" + run[0]), text = "", i, ch;
      for (i = 0; i < run[1].length; i++) {
        ch = run[1][i];
        if (LINES[ch]) {
          if (text) { span.appendChild(document.createTextNode(text)); text = ""; }
          span.appendChild(el("i", "pd-l pd-l-" + LINES[ch]));
        } else {
          text += ch;
        }
      }
      if (text) { span.appendChild(document.createTextNode(text)); }
      row.appendChild(span);
    });
  }

  function Player(root, demo) {
    var self = this, i;
    this.demo = demo;
    this.at = -1;
    this.playing = false;
    this.timer = null;
    this.userPaused = false;

    root.classList.add("pd");
    var bar = el("div", "pd-bar");
    bar.appendChild(el("span", "pd-dots"));
    bar.appendChild(el("span", "pd-title", "serial console of the POS firmware"));
    this.sceneLabel = el("span", "pd-scene");
    bar.appendChild(this.sceneLabel);

    var view = el("div", "pd-view");
    this.screen = el("div", "pd-screen");
    this.screen.setAttribute("role", "img");
    this.screen.setAttribute("aria-label",
      "Recording of the point-of-sale firmware's text screen. " +
      "The captions below describe each step.");
    this.rows = [];
    for (i = 0; i < demo.rows; i++) {
      this.rows.push(this.screen.appendChild(el("div", "pd-row")));
    }
    this.cursor = this.screen.appendChild(el("div", "pd-cursor"));
    this.cut = this.screen.appendChild(el("div", "pd-cut"));
    this.cut.appendChild(el("span", null, "POWER CUT"));
    view.appendChild(this.screen);

    var foot = el("div", "pd-foot");
    this.caption = foot.appendChild(el("p", "pd-caption"));
    this.keys = foot.appendChild(el("kbd", "pd-keys"));

    var ctl = el("div", "pd-ctl");
    this.button = ctl.appendChild(el("button", "pd-play"));
    this.button.type = "button";
    this.button.addEventListener("click", function () {
      self.userPaused = self.playing;
      if (self.playing) { self.pause(); } else { self.play(); }
    });
    var track = ctl.appendChild(el("div", "pd-track"));
    this.total = 0;
    this.start = [];
    demo.frames.forEach(function (f) { self.start.push(self.total); self.total += f.d; });
    this.segments = demo.scenes.map(function (scene, n) {
      var next = n + 1 < demo.scenes.length ? demo.scenes[n + 1].frame : demo.frames.length;
      var from = self.start[scene.frame];
      var to = next < demo.frames.length ? self.start[next] : self.total;
      var seg = el("button", "pd-seg");
      seg.type = "button";
      seg.style.flexGrow = to - from;
      seg.title = scene.title;
      seg.setAttribute("aria-label", "Go to: " + scene.title);
      seg.appendChild(el("span", "pd-fill"));
      seg.appendChild(el("span", "pd-name", scene.title));
      seg.addEventListener("click", function () {
        self.show(scene.frame);
        if (self.playing) { self.schedule(); }
      });
      track.appendChild(seg);
      return { el: seg, from: from, to: to, first: scene.frame, next: next };
    });

    root.appendChild(bar);
    root.appendChild(view);
    root.appendChild(foot);
    root.appendChild(ctl);

    this.show(0);
    this.setPlaying(false);

    var still = window.matchMedia &&
      window.matchMedia("(prefers-reduced-motion: reduce)").matches;
    if (!still && "IntersectionObserver" in window) {
      /* Play while it can be seen, unless the reader stopped it. */
      new IntersectionObserver(function (entries) {
        if (entries[0].isIntersecting) {
          if (!self.userPaused) { self.play(); }
        } else {
          self.pause();
        }
      }, { threshold: 0.4 }).observe(root);
    }
    document.addEventListener("visibilitychange", function () {
      if (document.hidden) { self.pause(); }
    });
  }

  /* Bring the screen to frame n: all frames up to it, in order, since each
   * holds only what changed. */
  Player.prototype.show = function (n) {
    var demo = this.demo, from = n > this.at ? this.at + 1 : 0, i, f, y;
    for (i = from; i <= n; i++) {
      f = demo.frames[i];
      for (y in f.rows) { fillRow(this.rows[y], f.rows[y]); }
    }
    f = demo.frames[n];
    this.at = n;
    if (f.cur && !f.fx) {
      this.cursor.style.display = "block";
      this.cursor.style.top = (f.cur[0] * 100 / demo.rows) + "%";
      this.cursor.style.left = (f.cur[1] * 100 / demo.cols) + "%";
    } else {
      this.cursor.style.display = "none";
    }
    this.screen.classList.toggle("pd-is-cut", f.fx === "cut");
    this.caption.textContent = demo.captions[f.c];
    this.keys.textContent = f.k || "";
    this.keys.style.visibility = f.k ? "visible" : "hidden";
    this.segments.forEach(function (s, k) {
      var done = n >= s.next, here = n >= s.first && n < s.next;
      s.el.classList.toggle("pd-here", here);
      var fill = s.el.firstChild;
      fill.style.transition = "none";
      fill.style.width = done ? "100%" : here ?
        (100 * (this.start[n] - s.from) / (s.to - s.from)) + "%" : "0";
      if (here) {
        this.sceneLabel.textContent = (k + 1) + "/" + this.segments.length +
          "  " + demo.scenes[k].title;
        if (this.playing) {
          /* Run the bar to the end of this frame while it is shown. */
          var end = 100 * (this.start[n] + f.d - s.from) / (s.to - s.from);
          void fill.offsetWidth;
          fill.style.transition = "width " + f.d + "ms linear";
          fill.style.width = end + "%";
        }
      }
    }, this);
  };

  Player.prototype.schedule = function () {
    var self = this;
    clearTimeout(this.timer);
    this.timer = setTimeout(function () {
      self.show((self.at + 1) % self.demo.frames.length);
      self.schedule();
    }, this.demo.frames[this.at].d);
  };

  Player.prototype.setPlaying = function (on) {
    this.playing = on;
    this.button.textContent = on ? "Pause" : "Play";
    this.button.setAttribute("aria-label", on ? "Pause the demonstration"
                                              : "Play the demonstration");
    this.button.classList.toggle("pd-is-playing", on);
  };

  Player.prototype.play = function () {
    if (this.playing) { return; }
    this.setPlaying(true);
    this.show(this.at);
    this.schedule();
  };

  Player.prototype.pause = function () {
    if (!this.playing) { return; }
    clearTimeout(this.timer);
    this.setPlaying(false);
    this.show(this.at);
  };

  function start() {
    if (!window.POS_DEMO) { return; }
    var nodes = document.querySelectorAll("[data-pos-demo]"), i;
    for (i = 0; i < nodes.length; i++) {
      nodes[i].textContent = "";
      new Player(nodes[i], window.POS_DEMO);
    }
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", start);
  } else {
    start();
  }
})();
