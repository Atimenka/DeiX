'use strict';

const result = document.getElementById('register-result');
const next = nextPath();
document.getElementById('to-login').href = `${lp('/login')}?next=${encodeURIComponent(next)}`;

(async () => {
  if (await fetchMe()) location.replace(next);
})();

const token = new URLSearchParams(location.search).get('token') || '';
if (token) history.replaceState(null, '', location.pathname);
const requestForm = document.getElementById('request-form');
const registerForm = document.getElementById('register-form');
let captchaReady;
if (token) {
  requestForm.hidden = true;
  (async () => {
    try {
      const data = await authApi({ action: 'registration_email', token });
      document.getElementById('email').value = data.email;
      registerForm.hidden = false;
      captchaReady = mountCaptcha(document.getElementById('captcha'));
    } catch (err) {
      showResult(result, 'err', err.message);
      requestForm.hidden = false;
      mountRequest();
    }
  })();
} else mountRequest();

function mountRequest() {
  const ready = mountCaptcha(document.getElementById('captcha-request'));
  requestForm.addEventListener('submit', async (event) => {
    event.preventDefault();
    const captcha = await ready;
    const button = document.getElementById('request-btn');
    button.disabled = true;
    try {
      await authApi({ action: 'request_registration', email: document.getElementById('request-email').value,
        website: document.getElementById('request-website').value, captcha: captcha.token() });
      showResult(result, 'ok', tr('Письмо отправлено. Откройте ссылку, чтобы завершить регистрацию.'));
    } catch (err) {
      showResult(result, 'err', err.message);
      captcha.reset();
    } finally { button.disabled = false; }
  });
}

const STRENGTH = [tr('Не короче 8 символов'), tr('Слабый пароль'), tr('Можно надёжнее'), tr('Хороший пароль'), tr('Отличный пароль')];

function passwordScore(password) {
  if (password.length < 8) return password ? 1 : 0;
  let score = 1;
  if (password.length >= 12) score += 1;
  if (/[a-z]/.test(password) && /[A-Z]/.test(password)) score += 1;
  if (/\d/.test(password) && /[^A-Za-z0-9]/.test(password)) score += 1;
  return Math.min(score, 4);
}

document.getElementById('password').addEventListener('input', (event) => {
  const score = passwordScore(event.target.value);
  document.getElementById('meter').className = `meter${score ? ` s${score}` : ''}`;
  document.getElementById('meter-hint').textContent = STRENGTH[score];
});

document.getElementById('register-form').addEventListener('submit', async (event) => {
  event.preventDefault();
  const password = document.getElementById('password').value;
  if (password !== document.getElementById('password2').value) {
    showResult(result, 'err', tr('Пароли не совпадают'));
    return;
  }
  const captcha = await captchaReady;
  const button = document.getElementById('register-btn');
  button.disabled = true;
  try {
    const data = await authApi({
      action: 'register',
      token,
      username: document.getElementById('username').value,
      email: document.getElementById('email').value,
      password,
      password2: document.getElementById('password2').value,
      website: document.getElementById('website').value,
      captcha: captcha.token(),
    });
    await unlockVault(data.user && data.user.id, password);
    location.assign(next);
  } catch (err) {
    showResult(result, 'err', err.message);
    captcha.reset();
    button.disabled = false;
  }
});
