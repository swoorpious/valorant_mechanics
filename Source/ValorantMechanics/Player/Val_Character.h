// Copyright 2025 swaroop. Personal Unreal Engine project inspired by VALORANT.


#pragma once

#include "CoreMinimal.h"
#include "PlayerSounds.h"

#include "ValorantMechanics/Core/Shared/PlayerDelegateDefinition.h"
#include "ValorantMechanics/Core/Shared/SocketData.h"
#include "ValorantMechanics/Core/Shared/PlayerStates.h"
#include "ValorantMechanics/Weapon/CommonWeapon.h"
#include "GameFramework/Character.h"
#include "PlayerComponents/Val_PlayerInventory.h"
#include "Val_Character.generated.h"


// forward declarations
class UVal_PlayerAnimInstance;
class UVal_InputComponent;
class UVal_CharacterMovementComponent;
class UVal_PlayerInventory;
class AVal_PlayerController;

class USkeletalMeshComponent;
class UCameraComponent;


UCLASS()
class VALORANTMECHANICS_API AVal_Character : public ACharacter
{
    GENERATED_BODY()

public:
    explicit AVal_Character(const FObjectInitializer& ObjectInitializer);

    /*
     * getter functions cuz im lazy
     */
    AVal_PlayerController* GetValPlayerController() const;
    AVal_Character* GetValCharacter();
    UVal_CharacterMovementComponent* GetValMovementComponent() const;
    UVal_PlayerAnimInstance* GetValAnimInstance() const;
    UVal_PlayerInventory* GetPlayerInventory() const;

    UFUNCTION(BlueprintType, BlueprintPure, Category = "Valorant Character")
    ACommonWeapon* getEquippedWeapon() const;

    UVal_WeaponAnimConfig* getCurrentAnimAsset() const;
    
    FOnWeaponChanged* getOnWeaponChangedDelegate();
    FOnWeaponStateChanged* getOnWeaponStateChangedDelegate();
    FOnMovementStateChanged* getOnMovementStateChangedDelegate();
    // broadcasts (accumulated recoil + this shot's spread) every time a bullet
    // fires, so the anim instance can align the arms to where it actually went.
    // FOnBulletFired must be added to PlayerDelegateDefinition.h, e.g.:
    //   DECLARE_MULTICAST_DELEGATE_OneParam(FOnBulletFired, const FVector2D&);
    FOnBulletFired* getOnBulletFiredDelegate();
    
    inline FRotator getLastLookRotator() const;

#pragma region COMPONENT SETUP
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Valorant Character|Character Setup|Scene")
    TObjectPtr<USceneComponent> sceneComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Valorant Character|Character Setup|Scene|Mesh", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<USkeletalMeshComponent> characterMesh;
    
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Valorant Character|Character Setup|Scene|Mesh", meta = (AllowPrivateAccess = "true"))
    float targetFOV = 60.f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Valorant Character|Character Setup|Scene|Mesh", meta = (AllowPrivateAccess = "true"))
    float targetRenderScaleInDepth = 0.1f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Valorant Character|Character Setup|Scene|Mesh|Camera", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UCameraComponent> characterMeshCamera;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Valorant Character|Character Setup|Scene|Mesh|Camera", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UAudioComponent> audioComponent;
    
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Valorant Character|Sounds", meta = (DisplayName="Movement Sound Cues"))
    TObjectPtr<UPlayerMovementSounds> moveSoundCues;
    
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Valorant Character|Mesh|Sockets")
    FPlayerSocketNames socketData;

#pragma endregion COMPONENT SETUP
    
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Valorant Character|Crouch")
    bool shouldUseCustomCrouchSolution = true;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Valorant Character|Crouch")
    float standingCapsuleHalfHeight = 110.f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Valorant Character|Crouch")
    float crouchedCapsuleHalfHeight = 50.f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Valorant Character|Crouch")
    float crouchTransitionDuration = 0.06f;

    UFUNCTION(BlueprintType, Category = "Valorant Character", meta = (BlueprintThreadSafe))
    void playMoveStateBasedAudioCue(
        const ECharMovementSounds state,
        const float volume = 1.f,
        const float pitch = 1.f
        ) const;
    
    // TODO: move these functions to protected scope and add try<action>weapon type functions
    void SpawnWeapon(const TSubclassOf<ACommonWeapon>& weaponToSpawn, bool shouldAutoEquip);
    void EquipWeapon(const EWeaponType weaponType, const EEquipType equipType);
    void UnequipWeapon(const EWeaponType weaponType) const;
    void pickupWeapon(EWeaponType weaponType);
    void DropWeapon(EWeaponType weaponType);
    bool isHoldingGun(); // melee is not a gun

    void AddMovementInput(FVector WorldDirection, float ScaleValue = 1, bool bForce = false) override;
    /**
     * @param lookVector The look value to add with no additional scaling
     * @param shouldCacheValue If should store this value for getLastLookValue()
     */
    void AddLookInput(const FVector2D lookVector);
    void SetLookInput(const FVector2D lookVector, bool shouldCacheValue);
    
    virtual void Jump() override;
    void Walk(bool started);
    void Crouch(bool bClientSimulation = false) override;
    void UnCrouch(bool bClientSimulation = false) override;
    // virtual void Falling() override;
    virtual void Landed(const FHitResult& Hit) override;

protected:
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaTime) override;
    virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

    // caching for some reason
    UPROPERTY() TObjectPtr<UVal_CharacterMovementComponent> _charMovementComponent = nullptr;
    UPROPERTY() TObjectPtr<UVal_PlayerAnimInstance> _playerAnimInstance = nullptr;
    UPROPERTY() TObjectPtr<UVal_PlayerInventory> _inventory = nullptr;

    /*
     * movement state tracking - updated every tick from actual input/movement
     * (see _updateMovementStateFromInput), broadcast through _onMovementStateChangedDelegate_
     * whenever it changes so the anim instance can react.
     */
    EMovementState _movementState = EMovementState::None;

    /**
     * yaw: actor rotation
     * pitch: relative scene component rotation
     * roll: 0.f (never adjusted)
     *
     * this is the player's recoil-free intended aim. weapon recoil is
     * applied visually via SetLookInput(..., shouldCacheValue=false), which
     * deliberately never touches this field - see ACommonWeapon::_updateRecoilVisual
     * and AddLookInput() below.
     */
    FRotator _lastLookRotation = FRotator::ZeroRotator;
    bool _isWalking = false; // true while the walk key (alternate movement) is held
    void _updateMovementState(EMovementState newState);
    void _updateMovementStateFromInput();

    bool _isCrouchTransitioning_ = false;
    float _crouchAlpha_ = 0.f;
    float _crouchFromHeight_ = 0.f;
    float _crouchToHeight_ = 0.f;
    void _startCrouchTransition(float targetHeight);
    void _updateCrouchTransition(float DeltaTime);

    // footstep logic
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Valorant Character|Sounds")
    float walkStepInterval = 0.5f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Valorant Character|Sounds")
    float runStepInterval = 0.3f;

    float _distanceSinceLastStep_ = 0.f;
    void _updateFootsteps(float DeltaTime);

private:
    
    // the character doesn't hold any state/calls to these delegates.
    // weapon and related components broadcast to these delegates, 
    // and (atm) anim instance subscribes to these.
    FOnWeaponChanged _onWeaponChangedDelegate_;
    FOnWeaponStateChanged _onWeaponStateChangedDelegate_;
    FOnMovementStateChanged _onMovementStateChangedDelegate_;
    FOnBulletFired _onBulletFiredDelegate_;

};