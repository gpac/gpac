import sys
import xml.etree.ElementTree as ET

results = ET.parse("testsuite/results/all_results.xml").find("TestSuiteResults")
if results is None:
    sys.exit("Missing TestSuiteResults in the testsuite report")

total = int(results.attrib["NumTests"])
passed = int(results.attrib["TestsPassed"])
errors = ("TestsFailed", "HashFailed", "HashMissing", "TestsLeaked", "TestsUnknown")
print(" ".join(f"{key}={value}" for key, value in results.attrib.items()))
if total <= 0 or passed != total or any(int(results.attrib[key]) for key in errors):
    sys.exit("testsuite failed")
