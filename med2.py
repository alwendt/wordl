#!/usr/bin/env python3
import sys
import json
import bisect


def median_of_sorted(arr):
    """Median of a single sorted array."""
    n = len(arr)
    mid = n // 2
    if n % 2 == 1:
        return float(arr[mid])
    else:
        return (arr[mid - 1] + arr[mid]) / 2.0


def count_le(arr, x):
    """Number of elements <= x in sorted arr (via binary search)."""
    return bisect.bisect_right(arr, x)


def count_ge(arr, x):
    """Number of elements >= x in sorted arr (via binary search)."""
    return len(arr) - bisect.bisect_left(arr, x)


def kth_in_two_sorted(a, b, k):
    """
    Find the k-th smallest (1-based) element in the union of two sorted arrays a and b
    using binary search on the value domain.
    Assumes arrays contain numeric values (typically ints).
    """
    if not a and not b:
        raise ValueError("Both arrays are empty; median is undefined.")

    # Establish search range for possible values.
    candidates = []
    if a:
        candidates.append((min(a), max(a)))
    if b:
        candidates.append((min(b), max(b)))

    lo = min(pair[0] for pair in candidates)
    hi = max(pair[1] for pair in candidates)

    # Binary search for the smallest value v such that
    # number of elements <= v is at least k.
    while lo < hi:
        mid = (lo + hi) // 2

        le_a = count_le(a, mid)
        le_b = count_le(b, mid)
        total_le = le_a + le_b

        # For debugging / demonstration, you can uncomment:
        # ge_a = count_ge(a, mid)
        # ge_b = count_ge(b, mid)
        # total_ge = ge_a + ge_b
        # print(f"trial={mid}, <= {total_le}, >= {total_ge}", file=sys.stderr)

        if total_le >= k:
            hi = mid
        else:
            lo = mid + 1

    return lo


def median_two_arrays(a, b):
    """
    Find the median of the combined multiset of values from arrays a and b.
    Uses binary search on the value space and counts of <= / >= via bisect.
    """
    a = sorted(a)
    b = sorted(b)

    n1, n2 = len(a), len(b)
    total = n1 + n2
    if total == 0:
        raise ValueError("Both arrays are empty; median is undefined.")

    # Initial trial median: average of the medians of each input array (as requested).
    med_a = median_of_sorted(a) if n1 > 0 else None
    med_b = median_of_sorted(b) if n2 > 0 else None
    if med_a is not None and med_b is not None:
        trial_median = (med_a + med_b) / 2.0
    else:
        # If one array is empty, the median is just the median of the other.
        trial_median = med_a if med_a is not None else med_b

    # For demonstration, show trial counts (can be removed or redirected to stderr).
    le_trial = (count_le(a, trial_median) if n1 > 0 else 0) + \
               (count_le(b, trial_median) if n2 > 0 else 0)
    ge_trial = (count_ge(a, trial_median) if n1 > 0 else 0) + \
               (count_ge(b, trial_median) if n2 > 0 else 0)
    print(f"Initial trial median (avg of array medians): {trial_median}")
    print(f"Elements <= trial: {le_trial}, elements >= trial: {ge_trial}")

    # Now use robust binary search to find the true median of the union.
    if total % 2 == 1:
        # Odd total length: median is the (total//2 + 1)-th smallest element.
        k = total // 2 + 1
        m = kth_in_two_sorted(a, b, k)
        return float(m)
    else:
        # Even total length: average of the two middle elements.
        k1 = total // 2
        k2 = total // 2 + 1
        m1 = kth_in_two_sorted(a, b, k1)
        m2 = kth_in_two_sorted(a, b, k2)
        return (m1 + m2) / 2.0


def main():
    """
    Expects a single line of JSON from stdin with the form:
        [[...array1...], [...array2...]]
    Example:
        echo '[[1, 3], [2]]' | python3 median_two_arrays.py
    """
    data = sys.stdin.read().strip()
    if not data:
        print("Please provide two arrays as JSON, e.g. [[1,3],[2,4,5]].", file=sys.stderr)
        sys.exit(1)

    try:
        arrs = json.loads(data)
        if not (isinstance(arrs, list) and len(arrs) == 2 and
                isinstance(arrs[0], list) and isinstance(arrs[1], list)):
            raise ValueError
    except Exception:
        print("Input must be JSON like [[1,3,5],[2,4,6]].", file=sys.stderr)
        sys.exit(1)

    a, b = arrs
    median_value = median_two_arrays(a, b)
    print(f"Median of combined arrays: {median_value}")


if __name__ == "__main__":
    main()

