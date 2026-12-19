# PostgreSQL runs this once, when its data volume is first created. The rights of this login are in
# server/db/002_app_role.sql.
psql -v ON_ERROR_STOP=1 -U "$POSTGRES_USER" -d "$POSTGRES_DB" -v password="$APP_DB_PASSWORD" <<'SQL'
CREATE ROLE connectboard_app LOGIN PASSWORD :'password';
SQL
