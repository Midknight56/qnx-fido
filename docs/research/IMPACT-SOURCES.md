# Impact sources

Fetched and read on 3 Dec 2026. Each quote is copied from the page at the address given.

| Fact | Quote | Source |
| --- | --- | --- |
| Stolen or misused credentials are the most common way in | "The report, which analyzed over 22,000 security incidents, including 12,195 confirmed data breaches, found that credential abuse (22%) and exploitation of vulnerabilities (20%) continue to be the leading initial attack vectors" | Verizon, 2025 Data Breach Investigations Report news release, 23 Apr 2025: https://www.verizon.com/about/news/2025-data-breach-investigations-report |
| A shared credential in industrial equipment, as a published flaw | "The affected device contains undocumented users and credentials." (CWE-798, CVE-2024-32740) | US CISA, ICS advisory ICSA-24-137-06, 16 May 2024: https://www.cisa.gov/news-events/ics-advisories/icsa-24-137-06 |
| Law now bans shared default passwords on connected products (UK, consumer products, in force 29 Apr 2024) | Passwords must be "unique per product" or "defined by the user of the product." | UK SI 2023/1007, Schedule 1: https://www.legislation.gov.uk/uksi/2023/1007/schedule/1 |

## Count: CISA industrial control advisories that name built in credentials

Counted on 3 Dec 2026 from US CISA's own machine readable advisories (CSAF files), checkout of
https://github.com/cisagov/CSAF at commit e0cb405 (1 Dec 2026), folder `csaf_files/OT/white`. Only ICSA advisories
count; medical advisories (ICSMA) are left out. An advisory counts when one of its flaws is tagged CWE-798 (hard coded
credentials), CWE-259 (hard coded password), CWE-1392 (default credentials) or CWE-1393 (default password). Run
[count_cisa_credentials.py](count_cisa_credentials.py) on a checkout to repeat it.

| Year | Advisories that name built in credentials | ICSA advisories | Share |
| --- | ---: | ---: | ---: |
| 2024 | 22 | 409 | 5.4% |
| 2025 | 18 | 482 | 3.7% |

2024: ICSA-24-011-03 (CWE-798), ICSA-24-011-09 (CWE-1392), ICSA-24-025-01 (CWE-798), ICSA-24-032-01 (CWE-798),
ICSA-24-046-05 (CWE-798), ICSA-24-065-01 (CWE-798), ICSA-24-067-01 (CWE-259), ICSA-24-093-01 (CWE-1392),
ICSA-24-123-01 (CWE-259, CWE-798), ICSA-24-130-02 (CWE-1392), ICSA-24-137-06 (CWE-259, CWE-798),
ICSA-24-151-01 (CWE-259), ICSA-24-151-04 (CWE-259), ICSA-24-165-19 (CWE-798), ICSA-24-179-01 (CWE-798),
ICSA-24-184-02 (CWE-259), ICSA-24-214-08 (CWE-798), ICSA-24-254-01 (CWE-798), ICSA-24-263-05 (CWE-798),
ICSA-24-268-04 (CWE-259), ICSA-24-331-03 (CWE-798), ICSA-24-345-01 (CWE-1392).

2025: ICSA-25-007-01 (CWE-1392, CWE-1393), ICSA-25-014-01 (CWE-259), ICSA-25-030-01 (CWE-259),
ICSA-25-044-05 (CWE-1392), ICSA-25-051-01 (CWE-798), ICSA-25-072-12 (CWE-259, CWE-798), ICSA-25-100-06 (CWE-798),
ICSA-25-114-06 (CWE-798), ICSA-25-126-01 (CWE-798), ICSA-25-126-03 (CWE-1392), ICSA-25-148-03 (CWE-798),
ICSA-25-162-10 (CWE-798), ICSA-25-217-02 (CWE-798), ICSA-25-224-02 (CWE-1392), ICSA-25-245-03 (CWE-798),
ICSA-25-261-06 (CWE-259), ICSA-25-310-03 (CWE-798), ICSA-25-338-05 (CWE-798).

What this count is: published flaws in industrial control products, one advisory per product line. What it is not:
how many field units or service tools share one password. We found no count for that, so the README does not claim
one.
