#!/usr/bin/env python

import requests
import pandas as pd
from io import StringIO

query = """
[out:csv(name, ::lon, ::lat; true; ",")]
[timeout:25]
[bbox:35.67778076887339,139.74629845909553,
      35.7122324550997,139.7719238098951];

(
    nwr["amenity"]["name"];
    nwr["building"]["name"];
);

out center;
"""

response = requests.post(
    "https://maps.vk.com/osm/tools/overpass/api/interpreter",
    data={"data": query},
    timeout=60
)

if not response.ok:
    print(response.status_code)
    print(response.text)

response.raise_for_status()
response.encoding = "utf-8"

df = pd.read_csv(StringIO(response.text))
df.columns = ["name", "lon", "lat"]

print(df.head(10))

df.to_csv("buildings.csv", index=False)
print("クエリー成功: buildings.csvに出力しました")
