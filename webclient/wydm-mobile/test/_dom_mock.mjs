export class FakeElement {
  constructor(tagName, ownerDocument) {
    this.tagName = String(tagName || "div").toUpperCase();
    this.ownerDocument = ownerDocument;
    this.children = [];
    this.parentNode = null;
    this.attributes = new Map();
    this.dataset = {};
    this.style = {};
    this._listeners = new Map();
    this._classSet = new Set();
    this.id = "";
    this.value = "";
    this.checked = false;
    this.type = "";
    this.placeholder = "";
    this.disabled = false;
    this.hidden = false;
    this._textContent = "";
    this._innerHTML = "";
    this._rect = { left: 0, top: 0, width: 120, height: 120, right: 120, bottom: 120 };
    this.classList = {
      add: (...cls) => cls.forEach((c) => c && this._classSet.add(c)),
      remove: (...cls) => cls.forEach((c) => this._classSet.delete(c)),
      toggle: (c, force) => {
        if (force === undefined) {
          if (this._classSet.has(c)) {
            this._classSet.delete(c);
            return false;
          }
          this._classSet.add(c);
          return true;
        }
        if (force) this._classSet.add(c);
        else this._classSet.delete(c);
        return Boolean(force);
      },
      contains: (c) => this._classSet.has(c),
    };
  }

  get className() {
    return Array.from(this._classSet).join(" ");
  }

  set className(val) {
    this._classSet = new Set(String(val || "").split(/\s+/).filter(Boolean));
  }

  get textContent() {
    if (this.children.length === 0) return this._textContent;
    return this._textContent + this.children.map((c) => c.textContent || "").join("");
  }

  set textContent(val) {
    this._textContent = String(val ?? "");
    this.children = [];
  }

  get innerHTML() {
    return this._innerHTML;
  }

  set innerHTML(val) {
    this._innerHTML = String(val ?? "");
    if (this._innerHTML === "") {
      this.children = [];
    }
  }

  appendChild(child) {
    if (!child) return child;
    if (child.parentNode) child.parentNode.removeChild(child);
    child.parentNode = this;
    this.children.push(child);
    return child;
  }

  removeChild(child) {
    const idx = this.children.indexOf(child);
    if (idx >= 0) {
      this.children.splice(idx, 1);
      child.parentNode = null;
    }
    return child;
  }

  remove() {
    if (this.parentNode) this.parentNode.removeChild(this);
  }

  setAttribute(name, value) {
    this.attributes.set(name, String(value));
    if (name === "id") this.id = String(value);
    if (name === "class") this.className = String(value);
    if (name.startsWith("data-")) {
      const camel = name.slice(5).replace(/-([a-z])/g, (_, ch) => ch.toUpperCase());
      this.dataset[camel] = String(value);
    }
  }

  getAttribute(name) {
    return this.attributes.has(name) ? this.attributes.get(name) : null;
  }

  addEventListener(type, fn) {
    if (!this._listeners.has(type)) this._listeners.set(type, new Set());
    this._listeners.get(type).add(fn);
  }

  removeEventListener(type, fn) {
    this._listeners.get(type)?.delete(fn);
  }

  dispatchEvent(ev) {
    const event = {
      target: this,
      currentTarget: this,
      defaultPrevented: false,
      propagationStopped: false,
      preventDefault() {
        this.defaultPrevented = true;
      },
      stopPropagation() {
        this.propagationStopped = true;
      },
      ...ev,
    };
    let node = this;
    while (node) {
      event.currentTarget = node;
      const set = node._listeners.get(event.type);
      if (set) {
        for (const fn of Array.from(set)) {
          fn(event);
        }
      }
      if (event.propagationStopped) break;
      node = node.parentNode;
    }
    return event;
  }

  setPointerCapture() {}
  releasePointerCapture() {}

  getBoundingClientRect() {
    return this._rect;
  }

  focus() {
    if (this.ownerDocument) this.ownerDocument.activeElement = this;
  }

  blur() {
    if (this.ownerDocument && this.ownerDocument.activeElement === this) {
      this.ownerDocument.activeElement = this.ownerDocument.body;
    }
  }

  matchesSelector(sel) {
    const s = String(sel || "").trim();
    if (!s) return false;
    if (s.startsWith("#")) return this.id === s.slice(1);
    if (s.startsWith(".")) return this._classSet.has(s.slice(1));
    const attrMatch = s.match(/^\[([a-zA-Z0-9_-]+)(?:="([^"]*)")?\]$/);
    if (attrMatch) {
      const val = this.getAttribute(attrMatch[1]);
      if (attrMatch[2] === undefined) return val !== null;
      return val === attrMatch[2];
    }
    return this.tagName === s.toUpperCase();
  }

  querySelectorAll(sel) {
    const out = [];
    const walk = (el) => {
      for (const child of el.children) {
        if (child.matchesSelector(sel)) out.push(child);
        walk(child);
      }
    };
    walk(this);
    return out;
  }

  querySelector(sel) {
    return this.querySelectorAll(sel)[0] || null;
  }

  click() {
    return this.dispatchEvent({ type: "click" });
  }
}

export function createFakeDom({ href = "http://10.24.96.74:9090/", userAgent = "Mozilla/5.0" } = {}) {
  const storage = new Map();
  const doc = {
    body: null,
    head: null,
    activeElement: null,
    createElement(tag) {
      return new FakeElement(tag, doc);
    },
    getElementById(id) {
      return doc.body.querySelector(`#${id}`) || doc.head.querySelector(`#${id}`);
    },
    querySelector(sel) {
      return doc.body.querySelector(sel) || doc.head.querySelector(sel);
    },
    querySelectorAll(sel) {
      return [...doc.head.querySelectorAll(sel), ...doc.body.querySelectorAll(sel)];
    },
  };
  doc.head = new FakeElement("head", doc);
  doc.body = new FakeElement("body", doc);
  doc.activeElement = doc.body;

  const winListeners = new Map();
  const url = new URL(href);
  const win = {
    location: { href: url.href, search: url.search, origin: url.origin, pathname: url.pathname },
    navigator: { userAgent },
    document: doc,
    localStorage: {
      getItem: (k) => (storage.has(k) ? storage.get(k) : null),
      setItem: (k, v) => storage.set(k, String(v)),
      removeItem: (k) => storage.delete(k),
    },
    addEventListener(type, fn) {
      if (!winListeners.has(type)) winListeners.set(type, new Set());
      winListeners.get(type).add(fn);
    },
    removeEventListener(type, fn) {
      winListeners.get(type)?.delete(fn);
    },
    dispatchEvent(ev) {
      const event = {
        defaultPrevented: false,
        propagationStopped: false,
        preventDefault() {
          this.defaultPrevented = true;
        },
        stopPropagation() {
          this.propagationStopped = true;
        },
        ...ev,
      };
      const set = winListeners.get(event.type);
      if (set) {
        for (const fn of Array.from(set)) fn(event);
      }
      return event;
    },
  };

  return { doc, win, storage };
}
