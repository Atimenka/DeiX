-- Registration challenges contain no password or account; only a token hash.
create table public.registration_challenges (
  token_hash text primary key check (token_hash ~ '^[0-9a-f]{64}$'),
  email text not null,
  expires_at timestamptz not null,
  created_at timestamptz not null default now()
);
alter table public.registration_challenges enable row level security;
revoke all on public.registration_challenges from public, anon, authenticated;
grant all on public.registration_challenges to service_role;

-- Atomic consumption ensures a link cannot create two accounts concurrently.
create function public.consume_registration_challenge(p_token_hash text, p_email text)
returns boolean language plpgsql security definer set search_path = public as $$
begin
  delete from public.registration_challenges
    where token_hash = p_token_hash and email = p_email and expires_at > now();
  return found;
end $$;
revoke all on function public.consume_registration_challenge(text, text) from public, anon, authenticated;
grant execute on function public.consume_registration_challenge(text, text) to service_role;
