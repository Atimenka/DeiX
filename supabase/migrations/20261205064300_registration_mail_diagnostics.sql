-- Restricted operational diagnostics on pending registration challenges.
-- Only a status and a fixed category are stored, never provider response text.
alter table public.registration_challenges
  add column mail_error_status integer check (mail_error_status between 400 and 599),
  add column mail_error_category text check (mail_error_category in ('sender', 'api_key', 'ip', 'quota', 'account', 'network', 'other'));
