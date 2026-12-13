-- table.sql: the only table of the public live view: one row, with the last thing that the author's computer said and when.
-- It is written over again and again, and deleted when the sender stops. functions/live/ reads and writes it.
CREATE TABLE IF NOT EXISTS now (id INTEGER PRIMARY KEY CHECK (id = 1), at INTEGER NOT NULL, session INTEGER NOT NULL, said TEXT NOT NULL);
