#ifndef KERNEL_CA_BUNDLE_H
#define KERNEL_CA_BUNDLE_H

/* Mozilla kok sertifika paketi (PEM, ardisik birlestirilmis, 137 sertifika).
 * ca_bundle.c icinde uretilir -- bkz. o dosyanin basindaki not.
 * ca_bundle_pem_len, NULL-sonlandirici bayti DAHIL eder (mbedtls_x509_crt_parse
 * PEM girdiler icin bunu zorunlu kilar). */
extern const unsigned char ca_bundle_pem[];
extern const unsigned int ca_bundle_pem_len;

#endif /* KERNEL_CA_BUNDLE_H */
