Copy the "cyd" and "tiles" folders to the root of a FAT32 microSD card (32 GB or smaller).

/cyd/waypoints.csv   home + waypoints (name,lat,lon). Edit on a PC if you like; the device rewrites it.
/cyd/track/YYYYMMDD.csv   GPS breadcrumb log (unix time, lat, lon, altitude m), one file per day.
/cyd/cache/          downloaded radar/satellite/solar images and the satellite TLE cache (safe to delete).
/tiles/{z}/{x}/{y}.jpg   optional offline map tiles for the MAP page (256 px baseline JPEG).
                     Make them with tools/fetch_tiles.py. Without tiles the MAP page draws a metric grid.
