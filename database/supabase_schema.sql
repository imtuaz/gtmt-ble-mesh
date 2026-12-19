-- =====================================================================
-- supabase_schema.sql - Chay 1 lan trong Supabase: SQL Editor -> New query -> Run
-- =====================================================================

-- 1. Bang du lieu do
create table if not exists public.measurements (
  id          bigint generated always as identity primary key,
  device_id   text        not null,
  boot_count  integer     not null,
  meas_seq    integer     not null,
  sensor      text        not null check (sensor in ('si7021', 'dht22')),
  temp_c      real        check (temp_c between -40 and 125),
  rh          real        check (rh between 0 and 100),
  status      smallint    not null default 0,
  uptime_ms   bigint,
  ts_pc       timestamptz not null,
  uploaded_at timestamptz not null default now(),
  -- chong trung: PC gui lai cung 1 ban ghi thi server bo qua
  constraint uq_measurement unique (device_id, boot_count, meas_seq, sensor),
  -- ban ghi loi khong co gia tri, ban ghi OK phai co gia tri
  constraint ck_status_value check (
    (status = 0 and temp_c is not null and rh is not null) or
    (status <> 0 and temp_c is null and rh is null))
);
create index if not exists idx_meas_ts     on public.measurements (ts_pc desc);
create index if not exists idx_meas_sensor on public.measurements (sensor, ts_pc desc);

-- 2. Lich su thay doi cau hinh
create table if not exists public.config_events (
  id              bigint generated always as identity primary key,
  device_id       text        not null,
  period_s        integer     not null,
  adv_interval_ms integer     not null,
  filter_mode     smallint    not null,
  filter_n        smallint    not null,
  sensor_mask     smallint    not null,
  temp_unit       smallint    not null,
  ts_pc           timestamptz not null,
  uploaded_at     timestamptz not null default now()
);

-- 3. View thong ke theo gio (dung cho app PC va dashboard)
create or replace view public.stats_hourly
with (security_invoker = true) as
select date_trunc('hour', ts_pc)                 as hour,
       device_id,
       sensor,
       count(*)                                   as n,
       count(*) filter (where status <> 0)        as n_err,
       round(min(temp_c)::numeric, 2)             as t_min,
       round(max(temp_c)::numeric, 2)             as t_max,
       round(avg(temp_c)::numeric, 2)             as t_avg,
       round(min(rh)::numeric, 2)                 as rh_min,
       round(max(rh)::numeric, 2)                 as rh_max,
       round(avg(rh)::numeric, 2)                 as rh_avg
from public.measurements
group by 1, 2, 3;

-- 4. Bao mat: bat Row Level Security, chi tai khoan DA DANG NHAP moi doc/ghi
alter table public.measurements  enable row level security;
alter table public.config_events enable row level security;

drop policy if exists "auth read meas"   on public.measurements;
drop policy if exists "auth insert meas" on public.measurements;
drop policy if exists "auth read cfg"    on public.config_events;
drop policy if exists "auth insert cfg"  on public.config_events;

create policy "auth read meas"   on public.measurements  for select to authenticated using (true);
create policy "auth insert meas" on public.measurements  for insert to authenticated with check (true);
create policy "auth read cfg"    on public.config_events for select to authenticated using (true);
create policy "auth insert cfg"  on public.config_events for insert to authenticated with check (true);
-- Khong co policy UPDATE / DELETE -> du lieu chi them, khong sua/xoa duoc tu app.

-- Cap quyen ro rang cho Data API (project moi co the khong tu cap quyen cho bang tao bang SQL).
-- RLS o tren van quyet dinh dong nao duoc doc/ghi; anon khong co quyen gi.
revoke all on public.measurements, public.config_events, public.stats_hourly from anon;
grant select, insert on public.measurements, public.config_events to authenticated;
grant select on public.stats_hourly to authenticated;

-- 5. Kiem tra nhanh sau khi chay app:
-- select sensor, count(*), avg(temp_c), avg(rh) from measurements group by sensor;
-- select * from stats_hourly order by hour desc limit 20;
