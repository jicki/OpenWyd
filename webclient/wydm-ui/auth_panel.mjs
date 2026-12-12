import { t } from "./i18n.mjs";

export const AUTH_USERNAME_RE = /^[A-Za-z0-9_]{4,12}$/;
export const AUTH_NUMERIC_RE = /^\d{6}$/;
export const AUTH_PASSWORD_MIN_LEN = 8;
export const AUTH_PASSWORD_MAX_LEN = 11;

const utf8Encoder = new TextEncoder();

function utf8ByteLength(str) {
  return utf8Encoder.encode(String(str ?? "")).length;
}

function isValidNewPassword(password) {
  const pw = String(password ?? "");
  const bytes = utf8ByteLength(pw);
  if (bytes < AUTH_PASSWORD_MIN_LEN || bytes > AUTH_PASSWORD_MAX_LEN) return false;
  if (Array.from(pw).length < AUTH_PASSWORD_MIN_LEN) return false;
  if (pw.trim().length === 0) return false;
  if (pw.includes("\0")) return false;
  return true;
}

export function validateRegisterInput({
  username = "",
  password = "",
  confirmPassword = "",
  numericPassword = "",
} = {}) {
  const user = String(username ?? "").trim();
  if (!AUTH_USERNAME_RE.test(user)) {
    return { valid: false, reason: "invalid_username" };
  }
  const pw = String(password ?? "");
  if (!isValidNewPassword(pw)) {
    return { valid: false, reason: "invalid_password" };
  }
  if (String(confirmPassword ?? "") !== pw) {
    return { valid: false, reason: "password_mismatch" };
  }
  const num = String(numericPassword ?? "").trim();
  if (num !== "" && !AUTH_NUMERIC_RE.test(num)) {
    return { valid: false, reason: "invalid_numeric" };
  }
  return { valid: true, reason: null };
}

export function validateChangePasswordInput({
  username = "",
  oldPassword = "",
  newPassword = "",
  numericPassword = "",
} = {}) {
  const user = String(username ?? "").trim();
  if (!AUTH_USERNAME_RE.test(user)) {
    return { valid: false, reason: "invalid_username" };
  }
  const oldPw = String(oldPassword ?? "");
  const oldBytes = utf8ByteLength(oldPw);
  if (oldBytes === 0 || oldBytes > AUTH_PASSWORD_MAX_LEN || oldPw.includes("\0")) {
    return { valid: false, reason: "invalid_old_password" };
  }
  if (!isValidNewPassword(newPassword)) {
    return { valid: false, reason: "invalid_new_password" };
  }
  const num = String(numericPassword ?? "").trim();
  if (num !== "" && !AUTH_NUMERIC_RE.test(num)) {
    return { valid: false, reason: "invalid_numeric" };
  }
  return { valid: true, reason: null };
}

async function parseJsonSafe(response) {
  if (!response || typeof response.json !== "function") return null;
  try {
    return await response.json();
  } catch {
    return null;
  }
}

export function createAuthPanel({
  doc = globalThis.document,
  getLocale = () => "en",
  fetchFn = (...args) => globalThis.fetch(...args),
  apiBase = "",
  onStatus = () => {},
} = {}) {
  const state = {
    mode: "register",
    inFlight: false,
    register: {
      username: "",
      password: "",
      confirmPassword: "",
      numericPassword: "",
    },
    change: {
      username: "",
      oldPassword: "",
      newPassword: "",
      numericPassword: "",
    },
    feedbackText: "",
    feedbackTone: "info",
    feedbackKey: null,
    feedbackParams: null,
  };

  let composingCount = 0;

  const root = doc.createElement("section");
  root.className = "wydm-panel wydm-auth-panel";
  root.setAttribute("data-panel-id", "account");

  const heading = doc.createElement("h3");
  heading.className = "wydm-section-title";
  const subtitle = doc.createElement("p");
  subtitle.className = "wydm-section-subtitle";
  root.appendChild(heading);
  root.appendChild(subtitle);

  // Subtabs: Register | Change Password
  const subtabs = doc.createElement("div");
  subtabs.className = "wydm-subtabs";
  const regTabBtn = doc.createElement("button");
  regTabBtn.type = "button";
  regTabBtn.className = "wydm-subtab-btn";
  regTabBtn.setAttribute("data-testid", "auth-subtab-register");
  const chgTabBtn = doc.createElement("button");
  chgTabBtn.type = "button";
  chgTabBtn.className = "wydm-subtab-btn";
  chgTabBtn.setAttribute("data-testid", "auth-subtab-change");
  subtabs.appendChild(regTabBtn);
  subtabs.appendChild(chgTabBtn);
  root.appendChild(subtabs);

  function createField({ type, maxLength, testId, autocomplete, inputMode }) {
    const label = doc.createElement("label");
    label.className = "wydm-field";
    const span = doc.createElement("span");
    const input = doc.createElement("input");
    input.type = type;
    if (maxLength) input.maxLength = maxLength;
    if (autocomplete) input.setAttribute("autocomplete", autocomplete);
    if (inputMode) input.setAttribute("inputmode", inputMode);
    input.setAttribute("data-testid", testId);
    const hint = doc.createElement("small");
    hint.className = "wydm-field-hint";
    label.appendChild(span);
    label.appendChild(input);
    label.appendChild(hint);
    return { label, span, input, hint };
  }

  // Register Form Card
  const regForm = doc.createElement("form");
  regForm.className = "wydm-card wydm-auth-form";
  regForm.setAttribute("novalidate", "novalidate");
  regForm.setAttribute("data-testid", "auth-register-form");

  const regGrid = doc.createElement("div");
  regGrid.className = "wydm-two-col";
  const regUserF = createField({
    type: "text",
    maxLength: 12,
    testId: "auth-reg-username",
    autocomplete: "username",
  });
  const regPassF = createField({
    type: "password",
    maxLength: AUTH_PASSWORD_MAX_LEN,
    testId: "auth-reg-password",
    autocomplete: "new-password",
  });
  const regConfirmF = createField({
    type: "password",
    maxLength: AUTH_PASSWORD_MAX_LEN,
    testId: "auth-reg-confirm",
    autocomplete: "new-password",
  });
  const regNumericF = createField({
    type: "password",
    maxLength: 6,
    testId: "auth-reg-numeric",
    autocomplete: "off",
    inputMode: "numeric",
  });
  regGrid.appendChild(regUserF.label);
  regGrid.appendChild(regPassF.label);
  regGrid.appendChild(regConfirmF.label);
  regGrid.appendChild(regNumericF.label);
  regForm.appendChild(regGrid);

  const regActions = doc.createElement("div");
  regActions.className = "wydm-actions";
  const regSubmitBtn = doc.createElement("button");
  regSubmitBtn.type = "button";
  regSubmitBtn.className = "wydm-btn wydm-btn-primary";
  regSubmitBtn.setAttribute("data-testid", "auth-reg-submit");
  regActions.appendChild(regSubmitBtn);
  regForm.appendChild(regActions);
  root.appendChild(regForm);

  // Change Password Form Card
  const chgForm = doc.createElement("form");
  chgForm.className = "wydm-card wydm-auth-form";
  chgForm.setAttribute("novalidate", "novalidate");
  chgForm.setAttribute("data-testid", "auth-change-form");

  const chgGrid = doc.createElement("div");
  chgGrid.className = "wydm-two-col";
  const chgUserF = createField({
    type: "text",
    maxLength: 12,
    testId: "auth-chg-username",
    autocomplete: "username",
  });
  const chgOldF = createField({
    type: "password",
    maxLength: AUTH_PASSWORD_MAX_LEN,
    testId: "auth-chg-old-password",
    autocomplete: "current-password",
  });
  const chgNewF = createField({
    type: "password",
    maxLength: AUTH_PASSWORD_MAX_LEN,
    testId: "auth-chg-new-password",
    autocomplete: "new-password",
  });
  const chgNumericF = createField({
    type: "password",
    maxLength: 6,
    testId: "auth-chg-numeric",
    autocomplete: "off",
    inputMode: "numeric",
  });
  chgGrid.appendChild(chgUserF.label);
  chgGrid.appendChild(chgOldF.label);
  chgGrid.appendChild(chgNewF.label);
  chgGrid.appendChild(chgNumericF.label);
  chgForm.appendChild(chgGrid);

  const chgActions = doc.createElement("div");
  chgActions.className = "wydm-actions";
  const chgSubmitBtn = doc.createElement("button");
  chgSubmitBtn.type = "button";
  chgSubmitBtn.className = "wydm-btn wydm-btn-primary";
  chgSubmitBtn.setAttribute("data-testid", "auth-chg-submit");
  chgActions.appendChild(chgSubmitBtn);
  chgForm.appendChild(chgActions);
  root.appendChild(chgForm);

  // Live feedback line
  const feedbackEl = doc.createElement("div");
  feedbackEl.className = "wydm-status";
  feedbackEl.setAttribute("role", "status");
  feedbackEl.setAttribute("aria-live", "polite");
  feedbackEl.setAttribute("data-testid", "auth-feedback");
  root.appendChild(feedbackEl);

  function setFeedback(tone, key, params = {}) {
    state.feedbackTone = tone;
    state.feedbackKey = key;
    state.feedbackParams = params;
    state.feedbackText = key ? t(getLocale(), key, params) : "";
    onStatus(state.feedbackText, state.feedbackTone);
    render({ forceInputs: false });
  }

  function render({ forceInputs = false } = {}) {
    const loc = getLocale();
    heading.textContent = t(loc, "auth.title");
    subtitle.textContent = t(loc, "auth.subtitle");
    regTabBtn.textContent = t(loc, "auth.tabRegister");
    chgTabBtn.textContent = t(loc, "auth.tabChange");

    const isReg = state.mode === "register";
    regTabBtn.classList.toggle("is-active", isReg);
    regTabBtn.setAttribute("aria-selected", isReg ? "true" : "false");
    chgTabBtn.classList.toggle("is-active", !isReg);
    chgTabBtn.setAttribute("aria-selected", !isReg ? "true" : "false");

    regForm.style.display = isReg ? "block" : "none";
    chgForm.style.display = isReg ? "none" : "block";

    // Register labels & hints
    regUserF.span.textContent = t(loc, "auth.username");
    regUserF.hint.textContent = t(loc, "auth.hintUsername");
    regUserF.input.placeholder = t(loc, "auth.placeholderUsername");
    regPassF.span.textContent = t(loc, "auth.password");
    regPassF.hint.textContent = t(loc, "auth.hintPassword");
    regPassF.input.placeholder = t(loc, "auth.placeholderPassword");
    regConfirmF.span.textContent = t(loc, "auth.confirmPassword");
    regConfirmF.hint.textContent = t(loc, "auth.hintConfirm");
    regConfirmF.input.placeholder = t(loc, "auth.placeholderConfirm");
    regNumericF.span.textContent = t(loc, "auth.numericOptional");
    regNumericF.hint.textContent = t(loc, "auth.hintNumeric");
    regNumericF.input.placeholder = t(loc, "auth.placeholderNumeric");

    // Change-password labels & hints
    chgUserF.span.textContent = t(loc, "auth.username");
    chgUserF.hint.textContent = t(loc, "auth.hintUsername");
    chgUserF.input.placeholder = t(loc, "auth.placeholderUsername");
    chgOldF.span.textContent = t(loc, "auth.oldPassword");
    chgOldF.hint.textContent = t(loc, "auth.hintOldPassword");
    chgOldF.input.placeholder = t(loc, "auth.placeholderOldPassword");
    chgNewF.span.textContent = t(loc, "auth.newPassword");
    chgNewF.hint.textContent = t(loc, "auth.hintPassword");
    chgNewF.input.placeholder = t(loc, "auth.placeholderNewPassword");
    chgNumericF.span.textContent = t(loc, "auth.newNumericOptional");
    chgNumericF.hint.textContent = t(loc, "auth.hintNumeric");
    chgNumericF.input.placeholder = t(loc, "auth.placeholderNumeric");

    // Sync input values without clobbering focused/composing inputs
    if (forceInputs || (composingCount === 0 && doc.activeElement !== regUserF.input)) {
      regUserF.input.value = state.register.username;
    }
    if (forceInputs || (composingCount === 0 && doc.activeElement !== regPassF.input)) {
      regPassF.input.value = state.register.password;
    }
    if (forceInputs || (composingCount === 0 && doc.activeElement !== regConfirmF.input)) {
      regConfirmF.input.value = state.register.confirmPassword;
    }
    if (forceInputs || (composingCount === 0 && doc.activeElement !== regNumericF.input)) {
      regNumericF.input.value = state.register.numericPassword;
    }
    if (forceInputs || (composingCount === 0 && doc.activeElement !== chgUserF.input)) {
      chgUserF.input.value = state.change.username;
    }
    if (forceInputs || (composingCount === 0 && doc.activeElement !== chgOldF.input)) {
      chgOldF.input.value = state.change.oldPassword;
    }
    if (forceInputs || (composingCount === 0 && doc.activeElement !== chgNewF.input)) {
      chgNewF.input.value = state.change.newPassword;
    }
    if (forceInputs || (composingCount === 0 && doc.activeElement !== chgNumericF.input)) {
      chgNumericF.input.value = state.change.numericPassword;
    }

    regSubmitBtn.disabled = state.inFlight;
    chgSubmitBtn.disabled = state.inFlight;
    regSubmitBtn.textContent = state.inFlight
      ? t(loc, "auth.submitting")
      : t(loc, "auth.submitRegister");
    chgSubmitBtn.textContent = state.inFlight
      ? t(loc, "auth.submitting")
      : t(loc, "auth.submitChange");

    if (state.feedbackKey) {
      state.feedbackText = t(loc, state.feedbackKey, state.feedbackParams || {});
    }
    feedbackEl.textContent = state.feedbackText;
    feedbackEl.className = `wydm-status is-${state.feedbackTone}`;
  }

  function bindInput(inputEl, onCommit) {
    inputEl.addEventListener("compositionstart", () => {
      composingCount += 1;
    });
    inputEl.addEventListener("compositionend", () => {
      composingCount = Math.max(0, composingCount - 1);
      onCommit(String(inputEl.value ?? ""));
    });
    inputEl.addEventListener("input", (e) => {
      if (e?.isComposing || composingCount > 0) return;
      onCommit(String(inputEl.value ?? ""));
    });
    inputEl.addEventListener("change", () => {
      onCommit(String(inputEl.value ?? ""));
    });
  }

  bindInput(regUserF.input, (v) => {
    state.register.username = v;
  });
  bindInput(regPassF.input, (v) => {
    state.register.password = v;
  });
  bindInput(regConfirmF.input, (v) => {
    state.register.confirmPassword = v;
  });
  bindInput(regNumericF.input, (v) => {
    state.register.numericPassword = v;
  });

  bindInput(chgUserF.input, (v) => {
    state.change.username = v;
  });
  bindInput(chgOldF.input, (v) => {
    state.change.oldPassword = v;
  });
  bindInput(chgNewF.input, (v) => {
    state.change.newPassword = v;
  });
  bindInput(chgNumericF.input, (v) => {
    state.change.numericPassword = v;
  });

  function setMode(nextMode) {
    state.mode = nextMode === "change" ? "change" : "register";
    state.feedbackKey = null;
    state.feedbackParams = null;
    state.feedbackText = "";
    state.feedbackTone = "info";
    render({ forceInputs: false });
  }

  function setRegisterState(patch = {}, { forceInputs = true } = {}) {
    if (patch.username !== undefined) state.register.username = String(patch.username);
    if (patch.password !== undefined) state.register.password = String(patch.password);
    if (patch.confirmPassword !== undefined) state.register.confirmPassword = String(patch.confirmPassword);
    if (patch.numericPassword !== undefined) state.register.numericPassword = String(patch.numericPassword);
    render({ forceInputs });
  }

  function setChangeState(patch = {}, { forceInputs = true } = {}) {
    if (patch.username !== undefined) state.change.username = String(patch.username);
    if (patch.oldPassword !== undefined) state.change.oldPassword = String(patch.oldPassword);
    if (patch.newPassword !== undefined) state.change.newPassword = String(patch.newPassword);
    if (patch.numericPassword !== undefined) state.change.numericPassword = String(patch.numericPassword);
    render({ forceInputs });
  }

  async function postAuthJson(endpoint, payload) {
    const url = `${apiBase}${endpoint}`;
    const response = await fetchFn(url, {
      method: "POST",
      headers: {
        "Content-Type": "application/json",
        Accept: "application/json",
      },
      body: JSON.stringify(payload),
    });
    const data = await parseJsonSafe(response);
    const retryAfter = response?.headers?.get?.("Retry-After") || "";
    return {
      status: Number(response?.status || 0),
      ok: Boolean(response?.ok),
      data,
      retryAfter,
    };
  }

  async function submitRegister() {
    if (state.inFlight) {
      return { ok: false, status: 0, data: null, error: "in_flight" };
    }
    const validation = validateRegisterInput(state.register);
    if (!validation.valid) {
      setFeedback("error", `auth.err.${validation.reason}`);
      return { ok: false, status: 0, data: null, error: validation.reason };
    }

    const username = state.register.username.trim();
    const numeric = state.register.numericPassword.trim();
    const payload = {
      username,
      password: state.register.password,
    };
    if (numeric !== "") {
      payload.numeric_password = numeric;
    }

    state.inFlight = true;
    render({ forceInputs: false });
    try {
      const res = await postAuthJson("/api/auth/register", payload);
      if (res.status === 201 || res.ok) {
        const createdUser = res.data?.username || username;
        state.register.password = "";
        state.register.confirmPassword = "";
        state.register.numericPassword = "";
        state.inFlight = false;
        setFeedback("ok", "auth.registerSuccess", {
          username: createdUser,
          id: res.data?.account_id ?? "",
        });
        render({ forceInputs: true });
        return { ok: true, status: res.status, data: res.data, error: null };
      }
      state.inFlight = false;
      if (res.status === 409) {
        setFeedback("error", "auth.err.conflict", { username });
      } else if (res.status === 429) {
        setFeedback("error", "auth.err.rateLimit", { retryAfter: res.retryAfter || "10" });
      } else if (res.status === 400) {
        setFeedback("error", "auth.err.badRequest", {
          detail: res.data?.error || "",
        });
      } else {
        setFeedback("error", "auth.err.server", {
          detail: res.data?.error || `HTTP ${res.status}`,
        });
      }
      return { ok: false, status: res.status, data: res.data, error: res.data?.error || `HTTP ${res.status}` };
    } catch (err) {
      state.inFlight = false;
      setFeedback("error", "auth.err.network");
      return { ok: false, status: 0, data: null, error: String(err?.message || err) };
    }
  }

  async function submitChangePassword() {
    if (state.inFlight) {
      return { ok: false, status: 0, data: null, error: "in_flight" };
    }
    const validation = validateChangePasswordInput(state.change);
    if (!validation.valid) {
      setFeedback("error", `auth.err.${validation.reason}`);
      return { ok: false, status: 0, data: null, error: validation.reason };
    }

    const username = state.change.username.trim();
    const numeric = state.change.numericPassword.trim();
    const payload = {
      username,
      old_password: state.change.oldPassword,
      new_password: state.change.newPassword,
    };
    if (numeric !== "") {
      payload.numeric_password = numeric;
    }

    state.inFlight = true;
    render({ forceInputs: false });
    try {
      const res = await postAuthJson("/api/auth/change-password", payload);
      if (res.status === 200 || res.ok) {
        const updatedUser = res.data?.username || username;
        state.change.oldPassword = "";
        state.change.newPassword = "";
        state.change.numericPassword = "";
        state.inFlight = false;
        setFeedback("ok", "auth.changeSuccess", { username: updatedUser });
        render({ forceInputs: true });
        return { ok: true, status: res.status, data: res.data, error: null };
      }
      state.inFlight = false;
      if (res.status === 401) {
        setFeedback("error", "auth.err.unauthorized");
      } else if (res.status === 429) {
        setFeedback("error", "auth.err.rateLimit", { retryAfter: res.retryAfter || "10" });
      } else if (res.status === 400) {
        setFeedback("error", "auth.err.badRequest", {
          detail: res.data?.error || "",
        });
      } else {
        setFeedback("error", "auth.err.server", {
          detail: res.data?.error || `HTTP ${res.status}`,
        });
      }
      return { ok: false, status: res.status, data: res.data, error: res.data?.error || `HTTP ${res.status}` };
    } catch (err) {
      state.inFlight = false;
      setFeedback("error", "auth.err.network");
      return { ok: false, status: 0, data: null, error: String(err?.message || err) };
    }
  }

  regTabBtn.addEventListener("click", () => setMode("register"));
  chgTabBtn.addEventListener("click", () => setMode("change"));
  regSubmitBtn.addEventListener("click", () => {
    void submitRegister();
  });
  chgSubmitBtn.addEventListener("click", () => {
    void submitChangePassword();
  });
  regForm.addEventListener("submit", (e) => {
    e?.preventDefault?.();
    void submitRegister();
  });
  chgForm.addEventListener("submit", (e) => {
    e?.preventDefault?.();
    void submitChangePassword();
  });

  render({ forceInputs: true });

  return {
    id: "account",
    element: root,
    getState: () => ({
      mode: state.mode,
      inFlight: state.inFlight,
      register: { ...state.register },
      change: { ...state.change },
      feedbackText: state.feedbackText,
      feedbackTone: state.feedbackTone,
    }),
    setMode,
    setRegisterState,
    setChangeState,
    submitRegister,
    submitChangePassword,
    refresh: () => render({ forceInputs: false }),
    renderLocale: () => render({ forceInputs: false }),
  };
}
