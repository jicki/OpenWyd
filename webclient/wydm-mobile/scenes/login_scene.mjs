import { validateRegisterInput } from "../../wydm-ui/auth_panel.mjs";

function stopCanvasBleed(el) {
  for (const type of ["pointerdown", "pointerup", "mousedown", "mouseup", "touchstart", "touchend", "click"]) {
    el.addEventListener(type, (ev) => {
      ev.stopPropagation?.();
    });
  }
}

const REGISTER_ERROR_ZH = {
  invalid_username: "账号需为 4-12 位字母、数字或下划线",
  invalid_password: "密码需为 8-11 字节有效字符",
  password_mismatch: "两次输入的密码不一致",
  invalid_numeric: "二级密码需为 6 位数字（可留空）",
};

export function createLoginScene({ rootDocument, bridge, fetchFn = globalThis.fetch, apiBase = "" } = {}) {
  const doc = rootDocument;
  const root = doc.createElement("div");
  root.className = "wydm-scene-overlay";
  root.setAttribute("data-scene-root", "login");

  const card = doc.createElement("div");
  card.className = "wydm-login-card";
  stopCanvasBleed(card);

  const title = doc.createElement("h2");
  title.className = "wydm-brand-title";
  title.textContent = "命运之战 · WYD M";
  const subtitle = doc.createElement("p");
  subtitle.className = "wydm-brand-sub";
  subtitle.textContent = "阿米亚世界 3D 中文移动版";

  const tabRow = doc.createElement("div");
  tabRow.className = "wydm-tab-row";
  const loginTabBtn = doc.createElement("button");
  loginTabBtn.type = "button";
  loginTabBtn.className = "wydm-tab-btn is-active";
  loginTabBtn.setAttribute("data-tab", "login");
  loginTabBtn.textContent = "账号登录";

  const registerTabBtn = doc.createElement("button");
  registerTabBtn.type = "button";
  registerTabBtn.className = "wydm-tab-btn";
  registerTabBtn.setAttribute("data-tab", "register");
  registerTabBtn.textContent = "注册新号";
  tabRow.appendChild(loginTabBtn);
  tabRow.appendChild(registerTabBtn);

  // Login Form
  const loginForm = doc.createElement("form");
  loginForm.setAttribute("data-form", "login");

  const serverGroup = doc.createElement("div");
  serverGroup.className = "wydm-field-group";
  const serverLabel = doc.createElement("label");
  serverLabel.textContent = "选择大区";
  const serverSelect = doc.createElement("select");
  serverSelect.className = "wydm-select";
  serverSelect.setAttribute("data-field", "login-server");
  serverGroup.appendChild(serverLabel);
  serverGroup.appendChild(serverSelect);

  const accGroup = doc.createElement("div");
  accGroup.className = "wydm-field-group";
  const accLabel = doc.createElement("label");
  accLabel.textContent = "游戏账号";
  const accInput = doc.createElement("input");
  accInput.type = "text";
  accInput.className = "wydm-input";
  accInput.placeholder = "请输入账号 (4-12位)";
  accInput.setAttribute("data-field", "login-account");
  accInput.setAttribute("autocomplete", "username");
  accGroup.appendChild(accLabel);
  accGroup.appendChild(accInput);

  const pwGroup = doc.createElement("div");
  pwGroup.className = "wydm-field-group";
  const pwLabel = doc.createElement("label");
  pwLabel.textContent = "登录密码";
  const pwInput = doc.createElement("input");
  pwInput.type = "password";
  pwInput.className = "wydm-input";
  pwInput.placeholder = "请输入密码";
  pwInput.setAttribute("data-field", "login-password");
  pwInput.setAttribute("autocomplete", "current-password");
  pwGroup.appendChild(pwLabel);
  pwGroup.appendChild(pwInput);

  const loginBtn = doc.createElement("button");
  loginBtn.type = "submit";
  loginBtn.className = "wydm-primary-btn";
  loginBtn.setAttribute("data-action", "submit-login");
  loginBtn.textContent = "进入阿米亚世界";

  loginForm.appendChild(serverGroup);
  loginForm.appendChild(accGroup);
  loginForm.appendChild(pwGroup);
  loginForm.appendChild(loginBtn);

  // Register Form
  const regForm = doc.createElement("form");
  regForm.setAttribute("data-form", "register");
  regForm.hidden = true;

  function makeInputGroup(labelText, fieldName, type, placeholder) {
    const group = doc.createElement("div");
    group.className = "wydm-field-group";
    const lbl = doc.createElement("label");
    lbl.textContent = labelText;
    const inp = doc.createElement("input");
    inp.type = type;
    inp.className = "wydm-input";
    inp.placeholder = placeholder;
    inp.setAttribute("data-field", fieldName);
    group.appendChild(lbl);
    group.appendChild(inp);
    return { group, input: inp };
  }

  const regUser = makeInputGroup("新账号 (4-12位字母数字)", "reg-username", "text", "例如: WYDHERO01");
  const regPw = makeInputGroup("密码 (8-11位)", "reg-password", "password", "8-11位密码");
  const regConfirm = makeInputGroup("确认密码", "reg-confirm", "password", "再次输入密码");
  const regPin = makeInputGroup("6位数字安全锁 (选填)", "reg-pin", "password", "留空则免密直进");

  const regBtn = doc.createElement("button");
  regBtn.type = "submit";
  regBtn.className = "wydm-primary-btn";
  regBtn.setAttribute("data-action", "submit-register");
  regBtn.textContent = "立即注册";

  regForm.appendChild(regUser.group);
  regForm.appendChild(regPw.group);
  regForm.appendChild(regConfirm.group);
  regForm.appendChild(regPin.group);
  regForm.appendChild(regBtn);

  const statusEl = doc.createElement("div");
  statusEl.className = "wydm-status-msg";
  statusEl.setAttribute("data-role", "login-status");

  card.appendChild(title);
  card.appendChild(subtitle);
  card.appendChild(tabRow);
  card.appendChild(loginForm);
  card.appendChild(regForm);
  card.appendChild(statusEl);
  root.appendChild(card);

  let mode = "login";
  let composing = false;
  let renderedServerKey = "";
  let inFlight = false;

  for (const inp of [accInput, pwInput, regUser.input, regPw.input, regConfirm.input, regPin.input]) {
    inp.addEventListener("compositionstart", () => {
      composing = true;
    });
    inp.addEventListener("compositionend", () => {
      composing = false;
    });
    inp.addEventListener("keydown", (ev) => {
      if ((composing || ev?.isComposing || ev?.keyCode === 229) && ev?.key === "Enter") {
        ev.preventDefault?.();
        ev.stopPropagation?.();
      }
    });
  }

  function setMode(nextMode) {
    mode = nextMode === "register" ? "register" : "login";
    loginTabBtn.classList.toggle("is-active", mode === "login");
    registerTabBtn.classList.toggle("is-active", mode === "register");
    loginForm.hidden = mode !== "login";
    regForm.hidden = mode !== "register";
    statusEl.textContent = "";
  }

  loginTabBtn.addEventListener("click", () => setMode("login"));
  registerTabBtn.addEventListener("click", () => setMode("register"));

  loginForm.addEventListener("submit", (ev) => {
    ev.preventDefault?.();
    if (composing) return;
    const account = String(accInput.value || "").trim();
    const password = String(pwInput.value || "");
    const host = String(serverSelect.value || "");
    if (!account || !password) {
      statusEl.textContent = "请输入账号和密码";
      return;
    }
    statusEl.textContent = "正在连接服务器...";
    bridge?.login?.({ account, password, host });
  });

  regForm.addEventListener("submit", async (ev) => {
    ev.preventDefault?.();
    if (composing || inFlight) return;
    const input = {
      username: String(regUser.input.value || "").trim(),
      password: String(regPw.input.value || ""),
      confirmPassword: String(regConfirm.input.value || ""),
      numericPassword: String(regPin.input.value || "").trim(),
    };
    const check = validateRegisterInput(input);
    if (!check.valid) {
      statusEl.textContent = REGISTER_ERROR_ZH[check.reason] || "注册信息有误";
      return;
    }
    if (typeof fetchFn !== "function") {
      statusEl.textContent = "当前环境不支持在线注册";
      return;
    }
    inFlight = true;
    regBtn.disabled = true;
    statusEl.textContent = "正在创建账号...";
    try {
      const payload = { username: input.username, password: input.password };
      if (input.numericPassword) payload.numeric_password = input.numericPassword;
      const res = await fetchFn(`${apiBase}/api/auth/register`, {
        method: "POST",
        headers: { "Content-Type": "application/json", Accept: "application/json" },
        body: JSON.stringify(payload),
      });
      if (res?.ok || res?.status === 201) {
        accInput.value = input.username;
        pwInput.value = input.password;
        setMode("login");
        statusEl.textContent = "注册成功，点击「进入阿米亚世界」登录";
      } else {
        let errMsg = `注册失败 (HTTP ${res?.status || 0})`;
        try {
          const data = await res.json();
          if (data?.error) errMsg = String(data.error);
        } catch {
          // ignore parse errors
        }
        statusEl.textContent = errMsg;
      }
    } catch (err) {
      statusEl.textContent = `网络错误: ${err?.message || err}`;
    } finally {
      inFlight = false;
      regBtn.disabled = false;
    }
  });

  function renderServers(servers) {
    const list =
      Array.isArray(servers) && servers.length > 0
        ? servers
        : [{ id: 0, name: "阿米亚一区", host: "" }];
    const key = list.map((s) => `${s.id}:${s.name}:${s.host || ""}`).join("|");
    if (key === renderedServerKey) return;
    renderedServerKey = key;
    const prevVal = serverSelect.value;
    serverSelect.innerHTML = "";
    for (const s of list) {
      const opt = doc.createElement("option");
      opt.value = String(s.host || "");
      opt.textContent = String(s.name || `服务器 ${s.id}`);
      serverSelect.appendChild(opt);
    }
    if (prevVal && list.some((s) => String(s.host || "") === prevVal)) {
      serverSelect.value = prevVal;
    } else {
      serverSelect.value = String(list[0].host || "");
    }
  }

  renderServers([]);

  function render(snapshot) {
    if (!snapshot) return;
    renderServers(snapshot.state?.servers);
  }

  return {
    root,
    render,
    setMode,
    dispose() {
      root.remove();
    },
  };
}
