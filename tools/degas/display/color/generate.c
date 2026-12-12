/* Generate an approximate SDR display profile for the Xiaomi 14T N12A.
 * Use P3 primaries, D65 and the gamma 2.2 that KWin assumes for SDR.
 * No per-panel measurements, hardware calibration or VCGT.
 */
#include <lcms2.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    /* HACK(degas): round D65 y down by 0.000002 before ICC encoding.
     * With Little CMS 2.20 and KWin 6.8.4 this gives normalized white Y=1
     * instead of 0.99999988. The latter triggers an extra clamp and
     * full-screen pass in ColorPipeline::create() on the phone. */
    const cmsCIExyY white = {0.3127, 0.328998, 1};
    const cmsCIExyYTRIPLE primaries = {
        {0.680, 0.320, 1}, {0.265, 0.690, 1}, {0.150, 0.060, 1}
    };

    if (argc != 2)
        return EXIT_FAILURE;
    cmsToneCurve *gamma = cmsBuildGamma(NULL, 2.2);
    if (!gamma)
        return EXIT_FAILURE;
    cmsToneCurve *curves[] = { gamma, gamma, gamma };
    cmsHPROFILE profile = cmsCreateRGBProfile(&white, &primaries, curves);
    cmsFreeToneCurve(gamma);
    if (!profile)
        return EXIT_FAILURE;
    /* HACK(degas): signal identity calibration in our SDR pipeline
     * so KWin can eliminate the redundant post-blend gamma round trip.
     * Zero luminance fields leave KWin's SDR defaults intact. This is
     * an SDR profile for KWin only.
     * MHC2Type has nine big-endian words. Zero LUT size and
     * zero matrix offset specify identity. The typed Little CMS
     * writer expects non-empty curves, so emit the tag directly. */
    const unsigned char identity[36] = {'M', 'H', 'C', '2'};
    cmsMLU *desc = cmsMLUalloc(NULL, 1);
    int ok = desc && cmsMLUsetASCII(desc, "en", "US",
             "Xiaomi 14T - P3 D65 gamma 2.2 (estimated)")
             && cmsWriteTag(profile, cmsSigProfileDescriptionTag, desc)
             && cmsWriteRawTag(profile, cmsSigMHC2Tag, identity, sizeof(identity))
             && cmsMD5computeID(profile)
             && cmsSaveProfileToFile(profile, argv[1]);
    cmsMLUfree(desc);
    cmsCloseProfile(profile);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
